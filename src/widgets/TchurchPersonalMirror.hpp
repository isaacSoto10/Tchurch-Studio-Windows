// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "TchurchCueCamera.hpp"
#include <graphics/matrix4.h>
#include <cmath>
#include <unordered_set>

namespace tchurch {
inline vec2 mirrorBoxOrigin(obs_sceneitem_t *item)
{
	matrix4 transform;
	obs_sceneitem_get_box_transform(item, &transform);
	// The axis-aligned top left of the transformed unit square, including rotation.
	return {transform.t.x + std::min(0.f, transform.x.x) + std::min(0.f, transform.y.x),
		transform.t.y + std::min(0.f, transform.x.y) + std::min(0.f, transform.y.y)};
}

inline bool setItemMirrored(obs_sceneitem_t *item, bool mirror)
{
	vec2 scale;
	obs_sceneitem_get_scale(item, &scale);
	if (!std::isfinite(scale.x) || !scale.x || (scale.x < 0) == mirror) {
		return false;
	}

	auto *source = obs_sceneitem_get_source(item);
	const bool unbounded = obs_sceneitem_get_bounds_type(item) == OBS_BOUNDS_NONE;
	// An offline, unbounded input has no pixel width from which to recover its anchor. Retry on reconnect.
	if (unbounded && (!obs_source_get_width(source) || !obs_source_get_height(source))) {
		return false;
	}

	obs_sceneitem_force_update_transform(item);
	const vec2 before = mirrorBoxOrigin(item);
	scale.x = -scale.x;
	obs_sceneitem_set_scale(item, &scale);
	if (unbounded) {
		obs_sceneitem_force_update_transform(item);
		const vec2 after = mirrorBoxOrigin(item);
		vec2 pos;
		obs_sceneitem_get_pos(item, &pos);
		pos.x += before.x - after.x;
		pos.y += before.y - after.y;
		obs_sceneitem_set_pos(item, &pos);
	}
	return true;
}

inline bool applyPersonalCameraMirror(obs_sceneitem_t *item, const char *deviceUID)
{
	auto *source = obs_sceneitem_get_source(item);
	if (!deviceUID || !*deviceUID || !cue_camera_detail::camera(source)) {
		return false;
	}
	const bool wanted = cue_camera_detail::device(source) == deviceUID;
	OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
	constexpr auto managed = "tchurch_personal_mirror";
	if (!wanted && !obs_data_get_bool(data, managed)) {
		return false;
	}

	const bool changed = setItemMirrored(item, wanted);
	if (changed && wanted) {
		obs_data_set_bool(data, managed, true);
	}
	if (!wanted) {
		vec2 scale;
		obs_sceneitem_get_scale(item, &scale);
		if (scale.x > 0) {
			obs_data_unset_user_value(data, managed);
			return true;
		}
	}
	return changed;
}

inline bool isPresentationMediaKind(const char *kind)
{
	for (const char *media : {"ffmpeg_source", "image_source", "vlc_source", "monitor_capture", "window_capture"}) {
		if (kind && !strcmp(kind, media))
			return true;
	}
	return false;
}

inline bool applyPersonalItemOrientation(obs_sceneitem_t *item, const char *deviceUID)
{
	if (!item || !deviceUID || !*deviceUID)
		return false;
	auto *source = obs_sceneitem_get_source(item);
	if (cue_camera_detail::camera(source))
		return applyPersonalCameraMirror(item, deviceUID);
	const char *kind = obs_source_get_unversioned_id(source);
	const bool browser = kind && !strcmp(kind, "browser_source");
	if (!browser && !isPresentationMediaKind(kind))
		return false;
	vec2 scale;
	obs_sceneitem_get_scale(item, &scale);
	if (scale.x >= 0.f)
		return false;
	OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
	const char *role = obs_data_get_string(data, "tchurch_role");
	if (obs_data_get_bool(data, "tchurch_background") || obs_data_get_bool(data, "tchurch_service_overlay") ||
	    obs_data_get_bool(data, "tchurch_audio_file") || (*role && strcmp(role, "content")))
		return false;
	// A browser can also be a guest camera or an authored overlay. Only its explicit content role is normalized.
	return (!browser || !strcmp(role, "content")) && setItemMirrored(item, false);
}

inline bool mirrorPersonalScene(obs_scene_t *scene, const char *deviceUID)
{
	if (!scene || !deviceUID || !*deviceUID)
		return false;
	struct Scan {
		const char *device;
		bool changed = false;
		std::vector<OBSScene> pending;
		std::unordered_set<obs_scene_t *> visited;
		void enqueue(obs_scene_t *next)
		{
			if (next && visited.insert(next).second)
				pending.emplace_back(next);
		}
	} scan{deviceUID, false, {}, {}};
	scan.enqueue(scene);
	while (!scan.pending.empty()) {
		auto current = std::move(scan.pending.back());
		scan.pending.pop_back();
		obs_scene_enum_items(current, [](obs_scene_t *, obs_sceneitem_t *item, void *opaque) {
			auto &s = *static_cast<Scan *>(opaque);
			auto *source = obs_sceneitem_get_source(item);
			if (auto *nested = obs_group_or_scene_from_source(source))
				s.enqueue(nested);
			else
				s.changed |= applyPersonalItemOrientation(item, s.device);
			return true;
		}, &scan);
	}
	return scan.changed;
}
} // namespace tchurch
