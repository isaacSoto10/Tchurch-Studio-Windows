// SPDX-License-Identifier: GPL-2.0-or-later
#include "../tchurch-services/TchurchBroadcastServices.h"
#include "../tchurch-home/Home.hpp"
#include "../widgets/TchurchPersonalVoice.hpp"
#include "../widgets/TchurchProduction.hpp"
#include <obs-frontend-api.h>
#include <obs.hpp>
#include <QAction>
#include "Studio.hpp"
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
QMainWindow *studio() { return static_cast<QMainWindow *>(obs_frontend_get_main_window()); }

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
	if (key == "guests") return tcwin::guests(studio());
	if (key == "chat") return tcwin::openChat(studio());
	if (key == "music") return tcwin::pickMedia(true);
	if (key == "media") return tcwin::pickMedia(false);
	if (key == "templates") return tcwin::openProducer(2);
	if (key == "prompter") return prompter();
	if (key == "destinations") return tcwin::showOutputs();
	const QHash<QString,QString> pages{
		{"agenda","/stream/agenda"},{"account","/stream/agenda"},{"audios","/stream/audios"},
		{"members","/stream/equipo"},{"webinars","/stream/webinars"}
	};
	QDesktopServices::openUrl(QUrl("https://www.tchurchapp.com" + pages.value(key, "/stream")));
}

extern "C" void tchurch_broadcast_shutdown_services(void)
{
	tcwin::shutdownOutputs();
	tchurch::PersonalVoice::stop();
}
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
