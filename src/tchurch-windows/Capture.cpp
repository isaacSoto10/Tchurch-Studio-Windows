// SPDX-License-Identifier: GPL-2.0-or-later
#include "../widgets/TchurchCaptureWindows.hpp"
#include "../widgets/TchurchPersonalVoice.hpp"
#include <obs-frontend-api.h>
#include <obs.hpp>
#include <QInputDialog>
#include <QDateTime>
#include <QMainWindow>
#include <atomic>
#include <cmath>

namespace tchurch {
const char *captureId(Capture type)
{
	switch (type) {
	case Capture::Camera:
		return "dshow_input";
	case Capture::Microphone:
		return "wasapi_input_capture";
	case Capture::Display:
		return "monitor_capture";
	case Capture::Window:
		return "window_capture";
	}
	return "";
}

const char *captureKey(Capture type)
{
	switch (type) {
	case Capture::Camera:
		return "video_device_id";
	case Capture::Microphone:
		return "device_id";
	case Capture::Display:
		return "monitor_id";
	case Capture::Window:
		return "window";
	}
	return "";
}

static QVector<Device> inputs(const char *kind, const char *field)
{
	QVector<Device> devices;
	const char *id = obs_get_latest_input_type_id(kind);
	auto *properties = id && *id ? obs_get_source_properties(id) : nullptr;
	if (!properties) {
		return {};
	}
	auto *list = obs_properties_get(properties, field);
	if (list && obs_property_get_type(list) == OBS_PROPERTY_LIST &&
	    obs_property_list_format(list) == OBS_COMBO_FORMAT_STRING) {
		for (size_t i = 0; i < obs_property_list_item_count(list); ++i) {
			if (obs_property_list_item_disabled(list, i)) {
				continue;
			}
			const auto label = QString::fromUtf8(obs_property_list_item_name(list, i));
			const auto value = QString::fromUtf8(obs_property_list_item_string(list, i));
			if (label.trimmed().isEmpty() || value.isEmpty() || value == "disabled" ||
			    label == "Tchurch Studio Camera") {
				continue;
			}
			devices.push_back({label, value});
		}
	}
	obs_properties_destroy(properties);
	return devices;
}

void listDevices(Capture type, DeviceCallback callback)
{
	auto devices = inputs(captureId(type), captureKey(type));
	QString description;
	if (devices.isEmpty()) {
		description =
			type == Capture::Camera || type == Capture::Microphone
				? "Windows no encontró dispositivos. Revisa la conexión y los permisos en Configuración > Privacidad y seguridad."
				: "Abre la ventana que quieres compartir y comprueba que esté visible.";
	}
	callback(std::move(devices), description);
}

namespace {
OBSSourceAutoRelease application;
int applicationChannel = -1;
QString appName;
std::atomic<qint64> lastSound{0};
void level(void *, obs_source_t *, const audio_data *audio, bool muted)
{
	if (!audio || muted || !audio->data[0]) {
		return;
	}
	auto *wave = reinterpret_cast<const float *>(audio->data[0]);
	for (uint32_t i = 0; i < audio->frames; ++i) {
		if (std::abs(wave[i]) > 0.0005f) {
			lastSound = QDateTime::currentMSecsSinceEpoch();
			break;
		}
	}
}
} // namespace

bool PersonalVoice::receiving()
{
	return active() && QDateTime::currentMSecsSinceEpoch() - lastSound.load() < 1200;
}
bool PersonalVoice::active()
{
	return application.Get() != nullptr;
}
QString PersonalVoice::status()
{
	return active() ? "Programa recibe el audio de " + appName
			: "Elige una ventana, por ejemplo ChatGPT. Su audio llegará al programa.";
}

void PersonalVoice::stop()
{
	if (!active()) {
		return;
	}
	obs_source_remove_audio_capture_callback(application, level, nullptr);
	obs_source_set_muted(application, true);
	OBSSourceAutoRelease current = obs_get_output_source(applicationChannel);
	if (current.Get() == application.Get()) {
		obs_set_output_source(applicationChannel, nullptr);
	}
	application = nullptr;
	applicationChannel = -1;
	appName.clear();
	lastSound = 0;
}

QString PersonalVoice::toggle()
{
	if (active()) {
		stop();
		return "Audio de aplicación detenido.";
	}
	const auto list = inputs("wasapi_process_output_capture", "window");
	if (list.empty()) {
		return "Abre la aplicación cuyo audio quieres compartir.";
	}
	QStringList windows;
	for (const auto &d : list) {
		windows << QString("%1. %2").arg(windows.size() + 1).arg(d.label);
	}
	bool ok = false;
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const auto selection = QInputDialog::getItem(
		main, "Compartir audio", "Todo el audio de la aplicación irá a Programa", windows, 0, false, &ok);
	const int index = windows.indexOf(selection);
	if (!ok || index < 0 || !obs_initialized()) {
		return "Audio de aplicación desactivado.";
	}
	for (int i = 8; i < MAX_CHANNELS; ++i) {
		OBSSourceAutoRelease current = obs_get_output_source(i);
		if (current) {
			continue;
		}
		OBSDataAutoRelease data = obs_data_create();
		obs_data_set_string(data, "window", list[index].value.toString().toUtf8().constData());
		application = obs_source_create_private("wasapi_process_output_capture", "Audio de aplicación", data);
		if (!application) {
			break;
		}
		applicationChannel = i;
		appName = list[index].label;
		obs_source_set_monitoring_type(application, OBS_MONITORING_TYPE_NONE);
		obs_source_add_audio_capture_callback(application, level, nullptr);
		obs_set_output_source(i, application);
		return status();
	}
	return "No se pudo conectar la aplicación. Comprueba las entradas de audio.";
}
} // namespace tchurch
