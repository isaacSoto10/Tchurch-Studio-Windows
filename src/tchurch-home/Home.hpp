// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
extern "C" void tchurch_open_home(void);
extern "C" void tchurch_home_initialize(void);
extern "C" void tchurch_open_clips(const char *path);
extern "C" void tchurch_preview_recording(const char *path);
extern "C" void tchurch_home_enter_scheduled(const char *eventId, const char *title, const char *isoDate,
					     const char *destinationSummary);
