// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
struct obs_scene;
class OBSBasic;
void InstallTchurchProduction(OBSBasic *main);
extern "C" void tchurch_arrange_guest_scene(obs_scene *scene, int64_t guestItemId);
