// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QObject>
#include <QString>
#include <functional>

namespace tcwin {
class Voice final : public QObject {
	struct Input;
	Input *input = nullptr;

public:
	std::function<void(const QString &, bool)> heard;
	std::function<void(const QString &)> state;
	explicit Voice(QObject *parent) : QObject(parent) {}
	~Voice() override;
	void listen();
	void stop(const QString &why = {});
	bool active() const { return input != nullptr; }
};
} // namespace tcwin
