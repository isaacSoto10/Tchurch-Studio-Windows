// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QByteArray>
#include <QString>
#include <functional>
#include <QWidget>
namespace tcwin {
QByteArray secret(const QString &name);
bool setSecret(const QString &name, const QByteArray &value);
bool cloudConfigured();
void cloudSettings(QWidget *parent);
using Answer = std::function<void(QString, QString)>;
void ask(QObject *context, const QString &question, bool chat, Answer answer);
} // namespace tcwin
