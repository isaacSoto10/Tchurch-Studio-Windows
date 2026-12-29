// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>
#include <QStringList>
#include <obs.h>

namespace tchurch {
// Frontend/UI thread only. Reading state never opens or starts a media file.
class PersonalMusic {
public:
	struct Status {
		QStringList titles;
		QString mirrorCameraDevice;
		int selected = -1;
		int volumeDb = -24;
		bool playing = false;
		bool available = false;
		bool enabled = false;
		QString message;
	};

	static Status status();
	static Status refresh();
	static Status select(int zeroBased);
	static Status toggle();
	static Status adjustVolume(int direction);
	static Status setVolumeDb(int volumeDb);
	static Status setMuted(bool muted);
	// Returns a retained current input for the music meter. The caller releases this reference.
	static obs_source_t *acquireInput();
	static void shutdown();
};
} // namespace tchurch
