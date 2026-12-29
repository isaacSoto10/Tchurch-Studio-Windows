// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "ProgramOutput.hpp"
#include "../widgets/TchurchHostControls.hpp"
#include "../widgets/TchurchPersonalMusic.hpp"
#include <obs-frontend-api.h>
#include <util/config-file.h>
#include <QTimer>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QComboBox>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QDialog>
#include <QFormLayout>
#include <QCheckBox>
#include <QProgressBar>
#include <QMessageBox>
#include <QPointer>
#include <QSignalBlocker>
#include <QRegularExpression>
#include <QHideEvent>
#include <QShowEvent>
#include <QFrame>
#include <cmath>
#include <algorithm>

namespace tcwin {
namespace {
bool isMic(obs_source_t *s)
{
	return s && qstrcmp(obs_source_get_unversioned_id(s), "wasapi_input_capture") == 0;
}
bool desktop(obs_source_t *s)
{
	return s && qstrcmp(obs_source_get_unversioned_id(s), "wasapi_output_capture") == 0;
}
QString selectedMonitor()
{
	const char *id = nullptr;
	obs_get_audio_monitoring_device(nullptr, &id);
	return QString::fromUtf8(id ? id : "default");
}
using Devices = QList<QPair<QString, QString>>;
Devices devices()
{
	Devices result;
	obs_enum_audio_monitoring_devices(
		[](void *p, const char *name, const char *id) {
			if (name && *name && id && *id) {
				static_cast<Devices *>(p)->push_back({QString::fromUtf8(name), QString::fromUtf8(id)});
			}
			return true;
		},
		&result);
	return result;
}
bool cable(const QString &name)
{
	static const QRegularExpression match(
		"CABLE[- A-Z]*Input|VoiceMeeter.*Input|virtual (audio|cable)|BlackHole|Synchronous Audio Router|VB-Audio.*Cable",
		QRegularExpression::CaseInsensitiveOption);
	return match.match(name).hasMatch();
}
bool canHear(obs_source_t *s)
{
	return obs_audio_monitoring_available() && !desktop(s) &&
	       qstrcmp(obs_source_get_unversioned_id(s), "wasapi_process_output_capture") != 0 &&
	       (!isMic(s) || headphones());
}
void route(obs_source_t *s, bool program, bool monitor)
{
	if (!s || obs_source_removed(s)) {
		return;
	}
	bool listen = monitor && canHear(s);
	auto mask = obs_source_get_audio_mixers(s);
	if (program) {
		mask |= 1u;
	} else {
		mask &= ~1u;
	}
	obs_source_set_audio_mixers(s, mask);
	// Preserve tracks 2–6. Removing track 1 is independent of the local monitor.
	obs_source_set_monitoring_type(s, listen ? OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT : OBS_MONITORING_TYPE_NONE);
	if (!obs_obj_is_private(s)) {
		obs_frontend_save();
	}
}
class Bar;
QPointer<Bar> bar;
class Bar final : public QWidget {
	QPushButton *speakers, *phones;
	QLabel *where, *program;
	QProgressBar *meter;
	QCheckBox *self, *duck;
	QTimer watch;
	ProgramOutput out;
	Devices list;
	bool shutdown = false;
	int ticks = 0;
	float peak = 0;
	QString audioId, defaultId;
	QString warning;
	std::vector<OBSWeakSource> inputs;
	QString nameFor(const QString &id) const
	{
		const auto wanted = id == "default" ? defaultId : id;
		for (const auto &d : list) {
			if (d.second == wanted) {
				return d.first;
			}
		}
		return {};
	}
	void inspect()
	{
		list = devices();
		audioId = selectedMonitor();
		defaultId = defaultEndpoint();
		const auto effective = audioId == "default" ? defaultId : audioId;
		const auto name = nameFor(audioId);
		if (!out.endpoint().isEmpty() &&
		    (out.endpoint() == effective || out.endpoint() == defaultId || nameFor(out.endpoint()).isEmpty())) {
			out.stop();
			warning = "Cable detenido · revisa el dispositivo de escucha.";
		}
		QString line = name.isEmpty() ? QString("Escucha local · sin dispositivo")
					      : QString("Escucho en %1").arg(name);
		if (out.stateOf() == ProgramOutput::Result::Ready) {
			line += "   ·   Programa → " + nameFor(out.endpoint());
		}
		if (out.stateOf() == ProgramOutput::Result::Connecting) {
			line += "   ·   Conectando cable…";
		}
		if (out.stateOf() == ProgramOutput::Result::Failed) {
			line += "   ·   Falló el cable";
		}
		if (!warning.isEmpty()) {
			line += "   ·   " + warning;
		}
		where->setText(where->fontMetrics().elidedText(line, Qt::ElideRight, std::max(100, where->width())));
		where->setToolTip(line);
		where->setAccessibleName(line);
	}
	void tick()
	{
		if (shutdown || !obs_initialized()) {
			return;
		}
		if (++ticks % 18 == 0 && (isVisible() || out.stateOf() != ProgramOutput::Result::Idle)) {
			inspect();
		}
		if (ticks % 7 == 0) {
			updateDucking();
		}
		if (!isVisible()) {
			return;
		}
		peak = std::max(peak * .84f, out.meter());
		auto db = peak > 0.0001f ? 20.f * std::log10(peak) : -80.f;
		meter->setValue(std::clamp(int(db + 60), 0, 60));
		program->setText(db < -58.f ? "Programa · sin señal"
					    : QString("Programa · %1 dB").arg(int(std::round(db))));
	}
	void updateDucking()
	{
		OBSSourceAutoRelease music = tchurch::PersonalMusic::acquireInput();
		if (!music) {
			return;
		}
		constexpr auto tag = "Tchurch · bajar al hablar";
		OBSSourceAutoRelease filter = obs_source_get_filter_by_name(music, tag);
		OBSSourceAutoRelease scene = obs_frontend_get_current_scene();
		auto source = scene ? tchurch::hostControls(obs_scene_from_source(scene)).mic : OBSSource{};
		if (!duck->isChecked() || !source || obs_source_muted(source) || !obs_source_active(source)) {
			if (filter) {
				obs_source_filter_remove(music, filter);
			}
			return;
		}
		const char *label = obs_source_get_name(source);
		if (filter) {
			OBSDataAutoRelease old = obs_source_get_settings(filter);
			if (qstrcmp(obs_data_get_string(old, "sidechain_source"), label) == 0) {
				return;
			}
		}
		OBSDataAutoRelease opts = obs_data_create();
		obs_data_set_string(opts, "sidechain_source", label);
		obs_data_set_double(opts, "ratio", 6.0);
		obs_data_set_double(opts, "threshold", -31.0);
		obs_data_set_int(opts, "attack_time", 35);
		obs_data_set_int(opts, "release_time", 550);
		obs_data_set_double(opts, "output_gain", 0);
		if (filter) {
			obs_source_update(filter, opts);
		} else {
			filter = obs_source_create_private("compressor_filter", tag, opts);
			if (filter) {
				obs_source_filter_add(music, filter);
			}
		}
	}
	void setMode(bool usePhones, bool apply)
	{
		if (!usePhones) {
			self->setChecked(false);
		}
		speakers->setChecked(!usePhones);
		phones->setChecked(usePhones);
		self->setVisible(usePhones);
		if (!apply) {
			return;
		}
		auto settings = prefs();
		settings.setValue("audio/headphones", usePhones);
		settings.setValue("audio/monitorMedia", true);
		settings.sync();
		for (auto &weak : inputs) {
			auto source = OBSGetStrongRef(weak);
			if (!source || obs_source_removed(source)) {
				continue;
			}
			const bool mic = isMic(source);
			const auto kind = QString::fromUtf8(obs_source_get_unversioned_id(source));
			const bool media = kind == "ffmpeg_source" || kind == "browser_source" || kind == "vlc_source";
			if (!mic && !media) {
				continue;
			}
			const bool programOn = (obs_source_get_audio_mixers(source) & 1u) &&
					       obs_source_get_monitoring_type(source) !=
						       OBS_MONITORING_TYPE_MONITOR_ONLY;
			route(source, programOn, mic ? usePhones && self->isChecked() : true);
		}
		warning.clear();
		inspect();
	}
	void hearingChanged(bool enabled)
	{
		for (auto &weak : inputs) {
			auto input = OBSGetStrongRef(weak);
			if (input && isMic(input)) {
				const bool send = (obs_source_get_audio_mixers(input) & 1u) &&
						  obs_source_get_monitoring_type(input) !=
							  OBS_MONITORING_TYPE_MONITOR_ONLY;
				route(input, send, enabled);
			}
		}
	}
	void outputs()
	{
		inspect();
		QDialog d(this);
		d.setWindowTitle("Audio · Programa y escucha");
		d.setMinimumWidth(500);
		auto *l = new QVBoxLayout(&d);
		auto tip = [l](const QString &text) {
			auto *p = new QLabel(text);
			p->setTextFormat(Qt::PlainText);
			p->setWordWrap(true);
			l->addWidget(p);
		};
		tip("PROGRAMA · PISTA 1\nLa señal para transmitir y grabar sale directamente de Tchurch. El medidor muestra la mezcla final. Elige las pistas adicionales en Ajustes.");
		tip("ESCUCHA LOCAL\nElige tus altavoces o audífonos. Los controles «Oír» deciden qué escuchas aquí.");
		auto *monitor = new QComboBox;
		monitor->setAccessibleName("Escucha local");
		auto *send = new QComboBox;
		send->setAccessibleName("Programa para otra aplicación");
		monitor->addItem("Predeterminado de Windows · " + nameFor("default"), "default");
		send->addItem("Sin cable · solo Tchurch", {});
		for (const auto &dev : list) {
			monitor->addItem(dev.first, dev.second);
			if (cable(dev.first)) {
				send->addItem(dev.first, dev.second);
			}
		}
		monitor->setCurrentIndex(std::max(0, monitor->findData(audioId)));
		send->setCurrentIndex(std::max(0, send->findData(out.endpoint())));
		l->addWidget(monitor);
		tip("STREAMYARD Y OTRAS APLICACIONES\nLa cámara virtual lleva video. Para compartir toda la mezcla, elige la entrada de un cable de audio virtual instalado en Windows. Usa su salida como micrófono del navegador.");
		l->addWidget(send);
		if (send->count() == 1) {
			tip("No se detectó un cable virtual. Puedes usar tu micrófono directamente en el navegador, sin la música ni los videos de Tchurch.");
		} else {
			tip("Evita capturar el cable o el audio de retorno del navegador en la misma mezcla. Esta conexión se apaga al cerrar el estudio.");
		}
		auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
		l->addWidget(buttons);
		buttons->button(QDialogButtonBox::Save)->setText("Aplicar");
		buttons->button(QDialogButtonBox::Cancel)->setText("Cancelar");
		connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
		connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
			const auto id = monitor->currentData().toString();
			const auto name = monitor->currentText();
			const auto bus = send->currentData().toString();
			if (!bus.isEmpty() && (bus == id || bus == defaultEndpoint())) {
				QMessageBox::warning(
					&d, "Audio",
					"Usa otro dispositivo para la escucha y como salida predeterminada de Windows. Así se evita realimentar el cable.");
				return;
			}
			if (id != selectedMonitor()) {
				if (!obs_set_audio_monitoring_device(name.toUtf8().constData(),
								     id.toUtf8().constData())) {
					QMessageBox::warning(&d, "Audio", "Windows no pudo seleccionar esa salida.");
					return;
				}
				if (auto *cfg = obs_frontend_get_profile_config()) {
					config_set_string(cfg, "Audio", "MonitoringDeviceName",
							  name.toUtf8().constData());
					config_set_string(cfg, "Audio", "MonitoringDeviceId", id.toUtf8().constData());
					config_save_safe(cfg, "tmp", nullptr);
				}
				self->setChecked(false);
				hearingChanged(false);
			}
			warning.clear();
			if (bus.isEmpty()) {
				out.stop();
			} else if (bus != out.endpoint() || out.stateOf() == ProgramOutput::Result::Failed) {
				out.open(bus);
			}
			inspect();
			d.accept();
		});
		d.exec();
	}
	static void event(obs_frontend_event evt, void *raw)
	{
		auto *s = static_cast<Bar *>(raw);
		if (evt == OBS_FRONTEND_EVENT_EXIT || evt == OBS_FRONTEND_EVENT_PROFILE_CHANGING ||
		    evt == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING) {
			s->inputs.clear();
			s->out.detach();
			if (evt == OBS_FRONTEND_EVENT_EXIT) {
				s->shutdown = true;
				s->watch.stop();
			}
		}
		if ((evt == OBS_FRONTEND_EVENT_PROFILE_CHANGED || evt == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED) &&
		    s->isVisible()) {
			s->out.attach();
		}
	}
	void showEvent(QShowEvent *event) override
	{
		QWidget::showEvent(event);
		if (!shutdown && obs_initialized()) {
			out.attach();
			inspect();
		}
	}
	void hideEvent(QHideEvent *event) override
	{
		QWidget::hideEvent(event);
		if (out.stateOf() == ProgramOutput::Result::Idle) {
			out.detach();
		}
	}

public:
	explicit Bar(QWidget *parent) : QWidget(parent)
	{
		setObjectName("tcAudioRoutes");
		setStyleSheet(
			"QWidget#tcAudioRoutes QLabel{color:#373648;font-size:12px;} QWidget#tcAudioRoutes QPushButton{background:white;color:#423975;border:1px solid #cdcadf;border-radius:6px;font-size:12px;padding:5px 8px;font-weight:600;} QWidget#tcAudioRoutes QPushButton:checked{background:#ece8ff;color:#403086;border-color:#9d8de9;} QWidget#tcAudioRoutes QCheckBox{color:#373648;font-size:12px;} QProgressBar{border:0;background:#dedee6;border-radius:3px;} QProgressBar::chunk{background:#149975;border-radius:3px;}");
		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 2);
		l->setSpacing(3);
		auto *r = new QHBoxLayout;
		l->addLayout(r);
		auto *below = new QHBoxLayout;
		l->addLayout(below);
		auto add = [this, r](const QString &title) {
			auto *b = new QPushButton(title, this);
			b->setCursor(Qt::PointingHandCursor);
			r->addWidget(b);
			return b;
		};
		speakers = add("Sin audífonos");
		phones = add("Con audífonos");
		speakers->setObjectName("tcSinAudifonos");
		phones->setObjectName("tcConAudifonos");
		speakers->setCheckable(true);
		phones->setCheckable(true);
		speakers->setToolTip("Oye música y videos en los altavoces sin devolver tu voz.");
		phones->setToolTip("Oye música y videos. Activa Oírme solo con audífonos conectados.");
		self = new QCheckBox("Oírme");
		r->addWidget(self);
		duck = new QCheckBox("Bajar música al hablar");
		duck->setChecked(prefs().value("audio/duck", false).toBool());
		r->addWidget(duck);
		r->addStretch();
		auto *setup = add("Salidas…");
		setup->setObjectName("tcOutputConfig");
		program = new QLabel("Programa · sin señal");
		program->setMinimumWidth(134);
		below->addWidget(program);
		meter = new QProgressBar;
		meter->setRange(0, 60);
		meter->setFixedSize(105, 7);
		meter->setTextVisible(false);
		meter->setAccessibleName("Nivel de salida de Programa");
		below->addWidget(meter);
		where = new QLabel;
		where->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		below->addWidget(where, 1);
		connect(setup, &QPushButton::clicked, this, [this] { outputs(); });
		connect(speakers, &QPushButton::clicked, this, [this] { setMode(false, true); });
		connect(phones, &QPushButton::clicked, this, [this] { setMode(true, true); });
		connect(self, &QCheckBox::toggled, this, [this](bool on) { hearingChanged(on); });
		connect(duck, &QCheckBox::toggled, this, [this](bool on) {
			prefs().setValue("audio/duck", on);
			updateDucking();
		});
		setMode(headphones(), false);
		connect(&watch, &QTimer::timeout, this, [this] { tick(); });
		watch.start(100);
		obs_frontend_add_event_callback(event, this);
	}
	~Bar() override
	{
		if (!shutdown && obs_initialized()) {
			obs_frontend_remove_event_callback(event, this);
		}
	}
	void sync(const std::vector<OBSSource> &sources)
	{
		inputs.clear();
		for (const auto &s : sources) {
			if (s) {
				inputs.emplace_back(OBSGetWeakRef(s));
			}
		}
	}
};
} // namespace
QWidget *audioBar(QWidget *parent)
{
	bar = new Bar(parent);
	return bar;
}
void audioSources(const std::vector<OBSSource> &sources)
{
	if (bar) {
		bar->sync(sources);
	}
}
bool localMonitor(obs_source_t *s)
{
	return canHear(s);
}
void setRoute(obs_source_t *s, bool program, bool monitor)
{
	route(s, program, monitor);
}
} // namespace tcwin
