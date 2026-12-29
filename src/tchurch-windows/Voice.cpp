// SPDX-License-Identifier: GPL-2.0-or-later
#include "Voice.hpp"
#include "Studio.hpp"
#include "../widgets/TchurchHostControls.hpp"
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QElapsedTimer>
#include <QFileInfo>
#include <obs-frontend-api.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <cmath>

namespace tcwin {
struct Voice::Input final : QObject {
	Voice *owner;
	OBSSource mic;
	QProcess process;
	QTimer clock;
	bool attached = false;
	std::mutex lock;
	std::array<int16_t, 192000> pcm{};
	size_t count = 0;
	size_t maxSamples = 0;
	int channels = 1;
	QString name;
	QElapsedTimer signal;
	explicit Input(Voice *parent, OBSSource source, const obs_audio_info &info)
		: QObject(parent),
		  owner(parent),
		  mic(std::move(source)),
		  maxSamples(std::min(pcm.size(), size_t(info.samples_per_sec))),
		  channels(std::max(1, int(get_audio_channels(info.speakers)))),
		  name(QString::fromUtf8(obs_source_get_name(mic)))
	{
	}
	static void grab(void *raw, obs_source_t *, const audio_data *audio, bool silent)
	{
		auto &in = *static_cast<Input *>(raw);
		if (!audio || !audio->data[0] || silent) {
			return;
		}
		std::unique_lock<std::mutex> hold(in.lock, std::try_to_lock);
		if (!hold || in.count + audio->frames > in.maxSamples) {
			return;
		}
		const auto *left = reinterpret_cast<const float *>(audio->data[0]);
		auto *right = in.channels > 1 ? reinterpret_cast<const float *>(audio->data[1]) : nullptr;
		for (size_t i = 0; i < audio->frames; ++i) {
			float v = right ? (left[i] + right[i]) * 0.5f : left[i];
			in.pcm[in.count++] = int16_t(std::clamp(v, -1.0f, 1.0f) * 32767);
		}
	}
	void detach()
	{
		clock.stop();
		if (attached && mic) {
			obs_source_remove_audio_capture_callback(mic, grab, this);
		}
		attached = false;
		mic = nullptr;
		process.disconnect(this);
		if (process.state() != QProcess::NotRunning) {
			process.closeWriteChannel();
			process.kill();
		}
	}
	void pump()
	{
		if (!mic || obs_source_removed(mic) || !obs_source_active(mic)) {
			owner->stop("El micrófono dejó de estar en la escena. Activa la escucha de nuevo.");
			return;
		}
		if (obs_source_muted(mic)) {
			owner->stop("Micrófono silenciado. Escucha desactivada.");
			return;
		}
		QByteArray bytes;
		{
			std::lock_guard<std::mutex> held(lock);
			if (count) {
				bytes = QByteArray(reinterpret_cast<const char *>(pcm.data()), qsizetype(count * 2));
			}
			count = 0;
		}
		if (bytes.isEmpty()) {
			if (signal.elapsed() > 8000) {
				owner->stop("El micrófono no entrega audio. Revisa el dispositivo.");
			}
			return;
		}
		signal.restart();
		if (process.bytesToWrite() > qint64(maxSamples * 2)) {
			owner->stop("El equipo no pudo seguir el ritmo de la voz. Reintenta.");
			return;
		}
		if (process.write(bytes) != bytes.size()) {
			owner->stop("No se pudo procesar el micrófono.");
		}
	}
	void start(unsigned rate)
	{
		connect(&process, &QProcess::readyReadStandardOutput, this, [this] {
			while (owner->input == this && process.canReadLine()) {
				const auto data = QJsonDocument::fromJson(process.readLine()).object();
				if (data["ready"].toBool() && !attached) {
					if (!mic || obs_source_removed(mic) || obs_source_muted(mic)) {
						owner->stop("Activa el micrófono del conductor.");
						return;
					}
					obs_source_add_audio_capture_callback(mic, grab, this);
					attached = true;
					signal.start();
					clock.start(50);
					owner->state("Escuchando · " + name);
				} else if (attached && mic && !obs_source_muted(mic) && obs_source_active(mic)) {
					const bool finalResult = data.contains("text");
					const auto phrase =
						data[finalResult ? "text" : "partial"].toString().simplified();
					if (!phrase.isEmpty()) {
						owner->heard(phrase, finalResult);
					}
				}
			}
		});
		connect(&process, &QProcess::errorOccurred, this, [this](auto) {
			if (owner->input == this) {
				owner->stop("No arrancó el reconocimiento local. Revisa la instalación.");
			}
		});
		connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
			if (owner->input == this) {
				owner->stop(QString("Escucha detenida (código %1).").arg(code));
			}
		});
		connect(&clock, &QTimer::timeout, this, [this] { pump(); });
		QTimer::singleShot(25000, this, [this] {
			if (owner->input == this && !attached) {
				owner->stop("El motor de voz no respondió.");
			}
		});
		process.setStandardErrorFile(QProcess::nullDevice());
		process.start(resource("speech/Escucha.exe"), {QString::number(rate)});
	}
};

Voice::~Voice()
{
	state = {};
	stop();
}
void Voice::stop(const QString &why)
{
	auto *old = input;
	input = nullptr;
	if (old) {
		old->detach();
		old->deleteLater();
	}
	if (state) {
		state(why.isEmpty() ? QStringLiteral("Escucha desactivada.") : why);
	}
}
void Voice::listen()
{
	if (input) {
		return;
	}
	obs_audio_info info{};
	OBSSourceAutoRelease scene = obs_frontend_get_current_scene();
	if (!scene || !obs_get_audio_info(&info)) {
		stop("Abre una escena antes de escuchar.");
		return;
	}
	auto host = tchurch::hostControls(obs_scene_from_source(scene));
	if (!host.mic || obs_source_removed(host.mic) || !obs_source_active(host.mic) ||
	    qstrcmp(obs_source_get_unversioned_id(host.mic), "wasapi_input_capture") != 0) {
		stop("Selecciona un micrófono activo del conductor en esta escena.");
		return;
	}
	if (obs_source_muted(host.mic)) {
		stop("El micrófono del conductor está silenciado.");
		return;
	}
	input = new Input(this, host.mic, info);
	state("Preparando el reconocimiento local…");
	input->start(info.samples_per_sec);
}
} // namespace tcwin
