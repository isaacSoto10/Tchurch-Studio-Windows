// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <obs.hpp>
#include <graphics/vec2.h>

namespace tchurch {

inline bool isBackground(obs_sceneitem_t *item)
{
	if (!item) {
		return false;
	}
	OBSDataAutoRelease metadata = obs_sceneitem_get_private_settings(item);
	return metadata && obs_data_get_bool(metadata, "tchurch_background");
}

// Borrowed, like obs_scene_find_sceneitem_by_id; retain it if used across scene changes.
inline obs_sceneitem_t *backgroundItem(obs_scene_t *scene)
{
	obs_sceneitem_t *result = nullptr;
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *data) {
			if (!isBackground(item)) {
				return true;
			}
			*static_cast<obs_sceneitem_t **>(data) = item;
			return false;
		},
		&result);
	return result;
}

namespace background_detail {

// Remove only items explicitly owned by the background feature. A manually duplicated
// background can carry the same marker. Other scenes may still use the underlying input.
inline bool removeExcept(obs_scene_t *scene, obs_sceneitem_t *keep)
{
	struct Removal {
		obs_sceneitem_t *keep;
		bool removed = false;
	} result{keep};
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *data) {
			auto &state = *static_cast<Removal *>(data);
			if (item != state.keep && isBackground(item)) {
				obs_sceneitem_remove(item);
				state.removed = true;
			}
			return true;
		},
		&result);
	return result.removed;
}

inline bool install(obs_scene_t *scene, obs_source_t *source, bool visible)
{
	if (!scene || !source || obs_source_removed(source) ||
	    !(obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO)) {
		return false;
	}
	struct Installation {
		obs_source_t *source;
		bool visible;
		bool installed = false;
	} state{source, visible};
	obs_scene_atomic_update(
		scene,
		[](void *data, obs_scene_t *target) {
			auto &state = *static_cast<Installation *>(data);
			auto *canvas = obs_scene_get_source(target);
			if (!canvas || obs_source_removed(canvas) || obs_source_removed(state.source)) {
				return;
			}
			const auto width = obs_source_get_width(canvas), height = obs_source_get_height(canvas);
			if (!width || !height) {
				return;
			}
			auto *item = obs_scene_add(target, state.source);
			if (!item) {
				return;
			}
			OBSDataAutoRelease metadata = obs_sceneitem_get_private_settings(item);
			if (!metadata) {
				obs_sceneitem_remove(item);
				return;
			}
			obs_data_set_bool(metadata, "tchurch_background", true);
			obs_data_set_string(metadata, "tchurch_role", "keep");

			obs_transform_info transform{};
			vec2_set(&transform.scale, 1.f, 1.f);
			transform.alignment = OBS_ALIGN_TOP | OBS_ALIGN_LEFT;
			transform.bounds_type = OBS_BOUNDS_SCALE_OUTER;
			transform.bounds_alignment = OBS_ALIGN_CENTER;
			vec2_set(&transform.bounds, static_cast<float>(width), static_cast<float>(height));
			transform.crop_to_bounds = true;
			obs_sceneitem_set_info2(item, &transform);
			obs_sceneitem_set_order_position(item, 0);
			obs_sceneitem_set_visible(item, state.visible);
			obs_sceneitem_set_locked(item, true);
			if (obs_sceneitem_get_order_position(item) != 0 || !obs_sceneitem_locked(item) ||
			    obs_sceneitem_visible(item) != state.visible) {
				obs_sceneitem_remove(item);
				return;
			}
			removeExcept(target, item);
			state.installed = true;
		},
		&state);
	return state.installed;
}

} // namespace background_detail

// The caller supplies the input settings (including the desired video looping policy).
inline bool replaceBackground(obs_scene_t *scene, const char *kind, const char *sourceName, obs_data_t *settings)
{
	if (!scene || !kind || !*kind || !sourceName || !*sourceName || !settings) {
		return false;
	}
	OBSSourceAutoRelease source = obs_source_create(kind, sourceName, settings, nullptr);
	if (!source) {
		return false;
	}
	if (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) {
		obs_source_set_muted(source, true);
	}
	if (background_detail::install(scene, source, true)) {
		return true;
	}
	// This invocation created the input; removing it cannot alter a former background.
	obs_source_remove(source);
	return false;
}

inline bool removeBackground(obs_scene_t *scene)
{
	bool removed = false;
	obs_scene_atomic_update(
		scene,
		[](void *data, obs_scene_t *target) {
			*static_cast<bool *>(data) = background_detail::removeExcept(target, nullptr);
		},
		&removed);
	return removed;
}

inline bool copyBackground(obs_scene_t *from, obs_scene_t *to)
{
	if (!from || !to || from == to) {
		return false;
	}
	struct Copy {
		OBSSourceAutoRelease source;
		bool visible = false;
	} copy;
	// Keep an input reference and release the source-scene lock before locking the destination.
	obs_scene_atomic_update(
		from,
		[](void *data, obs_scene_t *origin) {
			auto &copy = *static_cast<Copy *>(data);
			if (auto *item = backgroundItem(origin)) {
				copy.source = obs_source_get_ref(obs_sceneitem_get_source(item));
				copy.visible = obs_sceneitem_visible(item);
			}
		},
		&copy);
	return copy.source && background_detail::install(to, copy.source, copy.visible);
}

} // namespace tchurch
