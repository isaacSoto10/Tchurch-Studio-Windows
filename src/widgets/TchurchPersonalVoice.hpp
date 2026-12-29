// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>

namespace tchurch {
class PersonalVoice {
public:
	static QString toggle();
	static QString status();
	static bool active();
	static bool receiving();
	static void stop();
};
}
