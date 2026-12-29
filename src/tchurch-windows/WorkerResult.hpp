// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QJsonObject>

// Deliver the complete reply to the calling process before releasing WinRT resources.
int workerReply(const QJsonObject &data);
