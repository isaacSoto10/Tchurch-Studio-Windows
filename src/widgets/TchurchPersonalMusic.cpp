// SPDX-License-Identifier: GPL-2.0-or-later
#include "TchurchPersonalMusic.hpp"
#include "Studio.hpp"

#include <obs.hpp>
#include <obs-frontend-api.h>
#include <graphics/vec2.h>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <utility>

namespace tchurch {
namespace {
constexpr int minimumDb = -60;
constexpr int defaultDb = -24;
constexpr int stepDb = 3;
constexpr int firstAuxiliarySlot = 8;
constexpr int maximumTracks = 128;

QString localFolder()
{
	return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Tchurch Studio Broadcast/Musica";
}

void musicMuteChanged(void *context, calldata_t *event)
{
	// The Windows monitor applies the source fader, but ignores its muted flag.
	auto *source = static_cast<obs_source_t *>(context);
	const bool muted = calldata_bool(event, "muted");
	if (muted) {
		OBSDataAutoRelease meta=obs_source_get_private_settings(source);
		obs_data_set_bool(meta, "monitorBeforeMute",obs_source_get_monitoring_type(source)!=OBS_MONITORING_TYPE_NONE);
		obs_source_set_monitoring_type(source,OBS_MONITORING_TYPE_NONE);
	} else {
		OBSDataAutoRelease meta=obs_source_get_private_settings(source);
		if (obs_data_get_bool(meta,"monitorBeforeMute")) obs_source_set_monitoring_type(source,OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT);
	}
}

struct Controller {
	PersonalMusic::Status view;
	QString collection;
	QStringList paths;
	QString selectedPath;
	QElapsedTimer lastRead;
	qint64 stamp = -1, size = -1;
	bool registered = false, changing = false, closing = false;
	OBSSceneAutoRelease bus;
	OBSSourceAutoRelease input;
	int channel = -1;

	void release()
	{
		if (input) {
			signal_handler_disconnect(obs_source_get_signal_handler(input), "mute", musicMuteChanged, input.Get());
			obs_source_set_muted(input, true);
			obs_source_set_monitoring_type(input, OBS_MONITORING_TYPE_NONE);
			obs_source_media_stop(input);
		}
		if (channel >= 0) {
			OBSSourceAutoRelease occupant = obs_get_output_source(channel);
			if (bus && occupant.Get() == obs_scene_get_source(bus))
				obs_set_output_source(channel, nullptr);
		}
		channel = -1;
		bus = nullptr;
		input = nullptr;
		view.playing = false;
	}

	void readPlaylist()
	{
		if (lastRead.isValid() && lastRead.elapsed() < 1000)
			return;
		lastRead.start();
		const QFileInfo manifest(localFolder() + "/playlist.json");
		const qint64 currentStamp = manifest.lastModified().toMSecsSinceEpoch();
		const qint64 currentSize = manifest.size();
		if (currentStamp == stamp && currentSize == size)
			return;
		stamp = currentStamp;
		size = currentSize;

		QFile file(manifest.filePath());
		QJsonObject document;
		if (currentSize > 0 && currentSize <= 256 * 1024 && file.open(QIODevice::ReadOnly))
			document = QJsonDocument::fromJson(file.read(256 * 1024)).object();
		const QString target = document.value("collection").toString();
		const auto entries = document.value("tracks").toArray();
		QStringList titles;
		QStringList files;
		for (const auto entry : entries) {
			if (files.size() >= maximumTracks)
				break;
			const auto track = entry.toObject();
			const QString title = track.value("title").toString().trimmed();
			const QString path = track.value("path").toString();
			if (title.isEmpty() || path.isEmpty() || path.contains("://"))
				continue;
			const QString local = QDir::cleanPath(manifest.dir().absoluteFilePath(path));
			titles.append(title.left(160));
			files.append(local);
		}
		if (collection != target || (!selectedPath.isEmpty() && !files.contains(selectedPath)))
			release();
		collection = target;
		view.mirrorCameraDevice = document.value("mirrorCameraDevice").toString();
		paths = files;
		view.titles = titles;
		view.loop = tcwin::prefs().value("audio/loop", true).toBool();
		QSettings saved(localFolder() + "/music.ini", QSettings::IniFormat);
		if (!input) {
			selectedPath = saved.value("track").toString();
			view.volumeDb = std::clamp(saved.value("volumeDb", defaultDb).toInt(), minimumDb, 0);
		}
		view.selected = paths.indexOf(selectedPath);
		if (view.selected < 0 && !paths.isEmpty()) {
			view.selected = 0;
			selectedPath = paths.first();
		}
	}

	void persist()
	{
		QSettings saved(localFolder() + "/music.ini", QSettings::IniFormat);
		saved.setValue("track", selectedPath);
		saved.setValue("volumeDb", view.volumeDb);
	}

	bool ownsBus() const
	{
		if (channel < 0 || !bus)
			return false;
		OBSSourceAutoRelease source = obs_get_output_source(channel);
		return source.Get() == obs_scene_get_source(bus);
	}

	void sync()
	{
		if (closing || changing || !obs_initialized()) {
			view.available = view.enabled = view.playing = false;
			return;
		}
		readPlaylist();
		char *raw = obs_frontend_get_current_scene_collection();
		const QString current = QString::fromUtf8(raw ? raw : "");
		bfree(raw);
		view.enabled = collection.isEmpty() || collection == current;
		view.available = view.enabled && !paths.isEmpty();
		if (input && (!view.available || !ownsBus()))
			release();
		if (input) {
			// A native mixer fader can also change this source directly.
			const float gain = obs_source_get_volume(input);
			const int db = gain > 0.f ? int(std::lround(20.f * std::log10(gain))) : minimumDb;
			const int level = std::clamp(db, minimumDb, 0);
			if (level != view.volumeDb) {
				view.volumeDb = level;
				persist();
			}
		}
		view.playing = input && obs_source_media_get_state(input) == OBS_MEDIA_STATE_PLAYING;
	}

	bool makeBus(obs_data_t *settings)
	{
		// OBS reserves the first channels for Program and the profile's desktop/mic devices.
		// Choose an unused auxiliary channel only after the operator explicitly requests playback.
		int slot = MAX_CHANNELS - 1;
		for (; slot >= firstAuxiliarySlot; --slot) {
			OBSSourceAutoRelease occupant = obs_get_output_source(slot);
			if (!occupant)
				break;
		}
		if (slot < firstAuxiliarySlot) {
			view.message = "No hay un canal de audio libre para la música.";
			return false;
		}
		OBSSceneAutoRelease nextBus = obs_scene_create_private("Tchurch · Bus de música");
		OBSSourceAutoRelease nextInput = obs_source_create_private("ffmpeg_source", "Tchurch · Música", settings);
		auto *item = nextBus && nextInput ? obs_scene_add(nextBus, nextInput) : nullptr;
		if (!item) {
			view.message = "No se pudo abrir la música en este estudio.";
			return false;
		}
		// An MP3/M4A can carry cover art. Its visible item stays active for audio, but the visual is off canvas.
		vec2 position, bounds;
		vec2_set(&position, -16.f, -16.f);
		vec2_set(&bounds, 1.f, 1.f);
		obs_sceneitem_set_alignment(item, OBS_ALIGN_TOP | OBS_ALIGN_LEFT);
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_STRETCH);
		obs_sceneitem_set_bounds(item, &bounds);
		obs_sceneitem_set_pos(item, &position);
		obs_sceneitem_set_locked(item, true);
		obs_source_set_volume(nextInput, std::pow(10.f, float(view.volumeDb) / 20.f));
		obs_source_set_audio_mixers(nextInput, 1);
		OBSSourceAutoRelease occupant = obs_get_output_source(slot);
		if (occupant) {
			view.message = "Se ocupó el canal de música. Vuelve a intentarlo.";
			return false;
		}
		channel = slot;
		obs_set_output_source(channel, obs_scene_get_source(nextBus));
		bus = std::move(nextBus);
		input = std::move(nextInput);
		if (!ownsBus()) {
			release();
			view.message = "No se pudo reservar el canal de música.";
			return false;
		}
		// libobs follows the configured monitor (including WASAPI default) and deduplicates active loopback.
		if (obs_audio_monitoring_available()) {
			signal_handler_connect(obs_source_get_signal_handler(input), "mute", musicMuteChanged, input.Get());
			obs_source_set_monitoring_type(input, tcwin::monitorMedia() ? OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT : OBS_MONITORING_TYPE_NONE);
		}
		return true;
	}

	void play(int index)
	{
		if (!view.available || index < 0 || index >= paths.size())
			return;
		const QFileInfo file(paths.at(index));
		if (!file.isFile() || !file.isReadable()) {
			view.message = "No se encuentra el archivo de esta pista.";
			return;
		}
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_bool(settings, "is_local_file", true);
		obs_data_set_string(settings, "local_file", file.absoluteFilePath().toUtf8().constData());
		obs_data_set_bool(settings, "looping", view.loop);
		obs_data_set_bool(settings, "restart_on_activate", true);
		obs_data_set_bool(settings, "close_when_inactive", true);
		obs_data_set_bool(settings, "log_changes", false);
		if (!input) {
			if (!makeBus(settings))
				return;
		} else if (paths[index] != selectedPath) {
			obs_source_update(input, settings);
		} else {
			obs_source_media_restart(input);
		}
		selectedPath = paths[index];
		view.selected = index;
		view.message.clear();
		persist();
	}
};

Controller &controller()
{
	static Controller state;
	return state;
}

void frontendEvent(obs_frontend_event event, void *)
{
	auto &state = controller();
	if (event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING || event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP) {
		state.changing = true;
		state.release();
		state.view.available = state.view.enabled = false;
		state.view.message.clear();
	} else if (event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED || event == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
		state.changing = false;
	} else if (event == OBS_FRONTEND_EVENT_EXIT) {
		PersonalMusic::shutdown();
	}
}
} // namespace

PersonalMusic::Status PersonalMusic::refresh()
{
	auto &state = controller();
	if (!state.registered && !state.closing && obs_initialized()) {
		obs_frontend_add_event_callback(frontendEvent, nullptr);
		state.registered = true;
	}
	state.sync();
	return state.view;
}

void PersonalMusic::reload()
{
	auto &state=controller();
	state.stamp=-2;
	state.lastRead.invalidate();
	refresh();
}

void PersonalMusic::setLoop(bool on)
{
	auto &state=controller();
	tcwin::prefs().setValue("audio/loop",on);
	state.view.loop=on;
	if(!state.input)return;
	OBSDataAutoRelease data=obs_data_create();
	obs_data_set_bool(data,"looping",on);obs_source_update(state.input,data);
}

PersonalMusic::Status PersonalMusic::status() { return refresh(); }

PersonalMusic::Status PersonalMusic::select(int zeroBased)
{
	refresh();
	auto &state = controller();
	state.play(zeroBased);
	return refresh();
}

PersonalMusic::Status PersonalMusic::toggle()
{
	refresh();
	auto &state = controller();
	if (state.view.available) {
		const auto mediaState = state.input ? obs_source_media_get_state(state.input) : OBS_MEDIA_STATE_NONE;
		if (mediaState == OBS_MEDIA_STATE_PLAYING || mediaState == OBS_MEDIA_STATE_PAUSED)
			obs_source_media_play_pause(state.input, mediaState == OBS_MEDIA_STATE_PLAYING);
		else
			state.play(state.view.selected);
	}
	return refresh();
}

PersonalMusic::Status PersonalMusic::adjustVolume(int direction)
{
	const auto current = refresh();
	if (!direction || !current.available)
		return current;
	return setVolumeDb(current.volumeDb + (direction < 0 ? -stepDb : stepDb));
}

PersonalMusic::Status PersonalMusic::setVolumeDb(int volumeDb)
{
	refresh();
	auto &state = controller();
	if (state.view.available) {
		state.view.volumeDb = std::clamp(volumeDb, minimumDb, 0);
		if (state.input)
			obs_source_set_volume(state.input, std::pow(10.f, float(state.view.volumeDb) / 20.f));
		state.persist();
	}
	return state.view;
}

PersonalMusic::Status PersonalMusic::setMuted(bool muted)
{
	refresh();
	auto &state = controller();
	if (state.input)
		obs_source_set_muted(state.input, muted);
	return state.view;
}

obs_source_t *PersonalMusic::acquireInput()
{
	refresh();
	return obs_source_get_ref(controller().input);
}

void PersonalMusic::shutdown()
{
	auto &state = controller();
	state.closing = true;
	if (state.registered) {
		obs_frontend_remove_event_callback(frontendEvent, nullptr);
		state.registered = false;
	}
	state.release();
	state.view.enabled = state.view.available = false;
}
} // namespace tchurch
