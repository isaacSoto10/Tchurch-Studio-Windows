// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QString>
#include <memory>
namespace tcwin {
class ProgramOutput {
	struct State;
	std::unique_ptr<State> state;

public:
	enum class Result { Idle, Connecting, Ready, Failed };
	ProgramOutput();
	~ProgramOutput();
	void open(const QString &device);
	void stop();
	void attach();
	void detach();
	float meter();
	Result stateOf() const;
	QString endpoint() const;
};
QString defaultEndpoint();
} // namespace tcwin
