// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <obs.hpp>
#include <QMainWindow>
#include <QCoreApplication>
#include <QStringList>
#include <QUrl>
#include <QSettings>
#include <QDir>
#include <QStandardPaths>

namespace tcwin {
inline QString folder()
{
	const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Tchurch Studio Broadcast";
	QDir().mkpath(path);
	return path;
}
inline QString resource(const QString &name)
{
	return QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../../data/tchurch/" + name);
}
inline QSettings prefs() { return QSettings(folder() + "/studio.ini", QSettings::IniFormat); }
inline bool headphones() { return prefs().value("audio/headphones", false).toBool(); }
void installDesk(QMainWindow *);
void pickMedia(bool audio = false);
void addMedia(const QStringList &files);
bool takeLayout(bool withCamera);
bool returnToCamera();
OBSSource playback();
bool graphic(const QUrl &url);
void hideGraphic();
void note(const QString &message);
void markClip();
void installProducer(QMainWindow *);
void openProducer(int index=0);
bool showMessage(const QString &,const QString &,int seconds=0);
}
