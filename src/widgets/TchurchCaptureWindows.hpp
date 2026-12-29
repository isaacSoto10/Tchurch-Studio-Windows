// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QString>
#include <QVariant>
#include <QVector>
#include <functional>

namespace tchurch {
enum class Capture { Camera, Microphone, Display, Window };
struct Device {
	QString label;
	QVariant value;
};
using DeviceCallback = std::function<void(QVector<Device>, QString)>;
void listDevices(Capture type, DeviceCallback callback);
const char *captureId(Capture type);
const char *captureKey(Capture type);
} // namespace tchurch
