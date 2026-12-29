// SPDX-License-Identifier: GPL-2.0-or-later
#include "../tchurch-services/TchurchBroadcastServices.h"
#include "../tchurch-home/Home.hpp"
#include "../widgets/TchurchPersonalVoice.hpp"
#include "../widgets/TchurchProduction.hpp"
#include <obs-frontend-api.h>
#include <obs.hpp>
#include <QAction>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QMessageBox>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QTextEdit>
#include <QDockWidget>

namespace {
QString room;
QMainWindow *studio() { return static_cast<QMainWindow *>(obs_frontend_get_main_window()); }

void importMusic()
{
	const auto paths = QFileDialog::getOpenFileNames(studio(), "Añadir a Música", QStandardPaths::writableLocation(QStandardPaths::MusicLocation),
		"Audio (*.mp3 *.wav *.flac *.ogg *.aac *.m4a *.opus *.wma)");
	if (paths.isEmpty()) return;
	const auto dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Tchurch Studio Broadcast/Musica";
	QDir().mkpath(dir);
	const auto path = dir + "/playlist.json";
	QFile input(path);
	QJsonObject data;
	if (input.open(QIODevice::ReadOnly)) data = QJsonDocument::fromJson(input.readAll()).object();
	input.close();
	auto list = data["tracks"].toArray();
	for (const auto &p : paths) {
		bool exists = false;
		for (const auto &old : list)
			exists |= !old.toObject()["path"].toString().compare(p, Qt::CaseInsensitive);
		if (!exists && list.size() < 128)
			list.append(QJsonObject{{"path", p}, {"title", QFileInfo(p).completeBaseName()}});
	}
	data["tracks"] = list;
	QSaveFile file(path);
	const auto out = QJsonDocument(data).toJson();
	if (!file.open(QIODevice::WriteOnly) || file.write(out) != out.size() || !file.commit())
		QMessageBox::warning(studio(), "Música", "No se pudieron guardar las pistas.");
}
void prompter()
{
	const auto id = "tcWindowsPrompter";
	auto *dock = studio()->findChild<QDockWidget *>(id);
	if (!dock) {
		dock = new QDockWidget("Apuntes privados", studio());
		dock->setObjectName(id);
		auto *notes = new QTextEdit;
		notes->setAcceptRichText(false);
		notes->setPlaceholderText("Escribe aquí tu guion. No aparece en el programa.");
		notes->setStyleSheet("QTextEdit{font-size:23px;padding:12px;background:#191924;color:white;}");
		dock->setWidget(notes);
		studio()->addDockWidget(Qt::RightDockWidgetArea, dock);
	}
	dock->show();
	dock->raise();
}
}

extern "C" void tchurch_broadcast_open_service(const char *section)
{
	const auto key = QString::fromUtf8(section);
	if (key == "music") return importMusic();
	if (key == "prompter") return prompter();
	if (key == "destinations") {
		if (auto *action = studio()->findChild<QAction *>("action_Settings")) action->trigger();
		return;
	}
	const QHash<QString,QString> pages{
		{"agenda","/stream/agenda"},{"account","/stream/agenda"},{"audios","/stream/audios"},
		{"members","/stream/equipo"},{"webinars","/stream/webinars"}
	};
	QDesktopServices::openUrl(QUrl("https://www.tchurchapp.com" + pages.value(key, "/stream")));
}

extern "C" void tchurch_broadcast_set_room(const char *id) { room = QString::fromUtf8(id); }
extern "C" bool tchurch_broadcast_prompt_saved_outputs(bool) { return false; }
extern "C" unsigned long tchurch_broadcast_active_outputs(void) { return 0; }
extern "C" void tchurch_broadcast_shutdown_services(void) { tchurch::PersonalVoice::stop(); }
extern "C" bool tchurch_broadcast_set_guest_visible(obs_scene_t *scene, obs_source_t *guest, const char *, bool visible)
{
	auto *item = obs_scene_find_source(scene, obs_source_get_name(guest));
	if (!item || !obs_sceneitem_set_visible(item, visible)) return false;
	tchurch_arrange_guest_scene(scene, obs_sceneitem_get_id(item));
	obs_frontend_save();
	return true;
}
extern "C" void tchurch_preview_recording(const char *path)
{
	if (path && *path) QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromUtf8(path)));
}
extern "C" void tchurch_open_clips(const char *path)
{
	const QString file = path && *path ? QString::fromUtf8(path) :
		QFileDialog::getOpenFileName(studio(), "Abrir grabación", QStandardPaths::writableLocation(QStandardPaths::MoviesLocation),
			"Videos (*.mkv *.mp4 *.mov *.webm *.m4v)");
	if (!file.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(file));
}
