// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>

struct obs_scene;
struct obs_source;

#ifdef __cplusplus
extern "C" {
#endif
void tchurch_broadcast_open_service(const char *section);
// Main thread only. False requests the separate OBS confirmation, never an immediate start.
bool tchurch_broadcast_prompt_saved_outputs(bool primaryConfigured);
void tchurch_broadcast_set_room(const char *roomId);
bool tchurch_broadcast_set_guest_visible(struct obs_scene *scene, struct obs_source *guest, const char *mode, bool visible);
unsigned long tchurch_broadcast_active_outputs(void);
void tchurch_broadcast_shutdown_services(void);
#ifdef __cplusplus
}
#endif
