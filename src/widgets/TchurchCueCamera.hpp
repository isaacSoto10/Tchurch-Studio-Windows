// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <obs.hpp>
#include <graphics/vec2.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace tchurch {
namespace cue_camera_detail {
constexpr struct Cue {
	const char *scene;
	const char *group;
} cues[] = {{"Tchurch · Inicio", "Cámara desenfocada · Inicio"}, {"Tchurch · Cierre", "Cámara desenfocada · Cierre"}};

inline bool camera(obs_source_t *source)
{
	const char *kind = source ? obs_source_get_unversioned_id(source) : nullptr;
	return kind && !strcmp(kind, "dshow_input");
}

inline std::string device(obs_source_t *source)
{
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	return obs_data_get_string(settings, "video_device_id");
}

inline bool hasBlur(obs_scene_t *group)
{
	bool found = false;
	obs_source_enum_filters(
		obs_scene_get_source(group),
		[](obs_source_t *, obs_source_t *filter, void *opaque) {
			if (!strcmp(obs_source_get_unversioned_id(filter), "tchurch_camera_blur")) {
				*static_cast<bool *>(opaque) = true;
			}
		},
		&found);
	return found;
}

inline obs_scene_t *groupIn(obs_scene_t *scene, const Cue &cue)
{
	auto *item = scene ? obs_scene_find_source(scene, cue.group) : nullptr;
	return item && obs_sceneitem_is_group(item) ? obs_sceneitem_group_get_scene(item) : nullptr;
}

inline void appendScene(std::vector<OBSScene> &scenes, obs_scene_t *scene)
{
	if (scene && std::none_of(scenes.begin(), scenes.end(), [scene](const auto &s) { return s.Get() == scene; })) {
		scenes.emplace_back(scene);
	}
}

inline std::vector<OBSScene> parents(obs_scene_t *edited, const std::vector<OBSScene> &groups)
{
	std::vector<OBSScene> result;
	appendScene(result, edited);
	for (const auto &cue : cues) {
		OBSSourceAutoRelease source = obs_get_source_by_name(cue.scene);
		auto *scene = source ? obs_scene_from_source(source) : nullptr;
		auto *group = groupIn(scene, cue);
		if (group &&
		    std::any_of(groups.begin(), groups.end(), [group](const auto &g) { return g.Get() == group; })) {
			appendScene(result, scene);
		}
	}
	return result;
}

inline std::vector<OBSSceneItem> cameraItems(obs_scene_t *scene)
{
	std::vector<OBSSceneItem> result;
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *opaque) {
			if (camera(obs_sceneitem_get_source(item))) {
				static_cast<std::vector<OBSSceneItem> *>(opaque)->emplace_back(item);
			}
			return true;
		},
		&result);
	return result;
}
} // namespace cue_camera_detail

// Only designated cue groups participate. Duplicated guided layouts share the actual OBS group reference.
inline std::vector<OBSScene> cueCameraGroups(obs_scene_t *edited)
{
	using namespace cue_camera_detail;
	std::vector<OBSScene> groups;
	bool referenced = false;
	for (const auto &cue : cues) {
		OBSSourceAutoRelease canonical = obs_get_source_by_name(cue.scene);
		auto *group = groupIn(canonical ? obs_scene_from_source(canonical) : nullptr, cue);
		if (!group || !hasBlur(group)) {
			continue;
		}
		appendScene(groups, group);
		referenced |= groupIn(edited, cue) == group;
	}
	return referenced ? groups : std::vector<OBSScene>{};
}

inline OBSSource reusableCueCamera(obs_scene_t *edited, const char *deviceUID)
{
	using namespace cue_camera_detail;
	if (!edited || !deviceUID || !*deviceUID) {
		return {};
	}
	struct Search {
		const char *device;
		OBSSource selected;
		int score = -1;
		void consider(obs_source_t *source, int location)
		{
			if (!camera(source) || obs_source_removed(source) || !obs_source_get_base_width(source) ||
			    !obs_source_get_base_height(source)) {
				return;
			}
			OBSDataAutoRelease settings = obs_source_get_settings(source);
			if (obs_data_get_bool(settings, "enable_audio") ||
			    strcmp(obs_data_get_string(settings, "video_device_id"), device)) {
				return;
			}
			const int rank =
				location + (obs_source_active(source) ? 2 : 0) + (obs_source_showing(source) ? 1 : 0);
			if (rank > score) {
				selected = source;
				score = rank;
			}
		}
	} search{deviceUID, {}, -1};
	for (const auto &item : cameraItems(edited)) {
		search.consider(obs_sceneitem_get_source(item), obs_sceneitem_visible(item) ? 12 : 0);
	}
	for (const auto &group : cueCameraGroups(edited)) {
		for (const auto &item : cameraItems(group)) {
			search.consider(obs_sceneitem_get_source(item), 6);
		}
	}
	obs_enum_sources(
		[](void *opaque, obs_source_t *source) {
			static_cast<Search *>(opaque)->consider(source, 0);
			return true;
		},
		&search);
	return search.selected;
}

inline bool replaceCueCamera(obs_scene_t *edited, const std::vector<OBSScene> &groups, obs_source_t *selected)
{
	using namespace cue_camera_detail;
	if (!edited || groups.empty() || !camera(selected) || obs_source_removed(selected)) {
		return false;
	}
	struct Replacement {
		OBSScene group;
		OBSSceneItem old, added;
		int position = 0;
	};
	std::vector<Replacement> changes;
	std::vector<std::string> devices{device(selected)};
	for (const auto &group : groups) {
		const auto existing = cameraItems(group);
		if (!hasBlur(group) || existing.size() > 1) {
			return false;
		}
		OBSSceneItem old = existing.empty() ? OBSSceneItem{} : existing.front();
		if (old) {
			devices.push_back(device(obs_sceneitem_get_source(old)));
		}
		changes.push_back({group, old, {}, old ? obs_sceneitem_get_order_position(old) : 0});
	}

	// Prepare hidden references before replacing either old camera. Loading the item preserves crop, bounds,
	// lock, filters' parent (the group), private metadata and transitions without reopening the device.
	for (auto &change : changes) {
		if (change.old && obs_sceneitem_get_source(change.old) == selected) {
			continue;
		}
		OBSDataArrayAutoRelease saved = obs_data_array_create();
		OBSDataAutoRelease item = obs_data_create();
		if (change.old) {
			obs_sceneitem_save(change.old, saved);
			item = obs_data_array_item(saved, 0);
		} else {
			const vec2 scale{1, 1};
			obs_data_set_vec2(item, "scale", &scale);
			obs_video_info video{};
			const bool valid = obs_get_video_info(&video);
			const vec2 bounds{float(valid ? video.base_width : 1920),
					  float(valid ? video.base_height : 1080)};
			obs_data_set_vec2(item, "bounds", &bounds);
			obs_data_set_int(item, "bounds_type", OBS_BOUNDS_SCALE_OUTER);
			obs_data_set_bool(item, "bounds_crop", true);
		}
		obs_data_set_int(item, "id", 0);
		obs_data_set_string(item, "name", obs_source_get_name(selected));
		obs_data_set_string(item, "source_uuid", obs_source_get_uuid(selected));
		obs_data_set_bool(item, "visible", false);
		OBSDataArrayAutoRelease one = obs_data_array_create();
		obs_data_array_push_back(one, item);
		auto stage = [&] {
			obs_sceneitems_add(change.group, one);
			auto *added = obs_scene_find_source(change.group, obs_source_get_name(selected));
			if (added && obs_sceneitem_get_source(added) == selected) {
				change.added = added;
			}
		};
		obs_scene_atomic_update(
			change.group, [](void *fn, obs_scene_t *) { (*static_cast<decltype(stage) *>(fn))(); }, &stage);
		if (!change.added) {
			for (auto &prior : changes) {
				if (prior.added) {
					obs_sceneitem_remove(prior.added);
				}
			}
			return false;
		}
	}
	for (auto &change : changes) {
		auto commit = [&] {
			if (change.added) {
				if (change.old) {
					obs_sceneitem_remove(change.old);
				}
				obs_sceneitem_set_order_position(change.added, change.position);
			}
			obs_sceneitem_set_visible(change.added ? change.added.Get() : change.old.Get(), true);
		};
		obs_scene_atomic_update(
			change.group, [](void *fn, obs_scene_t *) { (*static_cast<decltype(commit) *>(fn))(); },
			&commit);
	}
	// A former version added the same physical camera directly above the blurred group. Park that reference
	// only in the edited shot and the canonical cues, preserving unrelated cameras and the normal scenes.
	for (const auto &scene : parents(edited, groups)) {
		auto apply = [&] {
			for (const auto &item : cameraItems(scene)) {
				auto *source = obs_sceneitem_get_source(item);
				const auto uid = device(source);
				if (source != selected &&
				    (uid.empty() || std::find(devices.begin(), devices.end(), uid) == devices.end())) {
					continue;
				}
				OBSDataAutoRelease meta = obs_sceneitem_get_private_settings(item);
				obs_data_set_bool(meta, "tchurch_layout_hidden", false);
				obs_sceneitem_set_visible(item, false);
			}
			if (scene.Get() == edited) {
				for (const auto &cue : cues) {
					auto *item = obs_scene_find_source(scene, cue.group);
					auto *group = groupIn(scene, cue);
					if (!group || std::none_of(groups.cbegin(), groups.cend(),
								   [&](const auto &g) { return group == g.Get(); })) {
						continue;
					}
					OBSDataAutoRelease meta = obs_sceneitem_get_private_settings(item);
					obs_data_set_bool(meta, "tchurch_layout_hidden", false);
					obs_sceneitem_set_visible(item, true);
				}
			}
		};
		obs_scene_atomic_update(
			scene, [](void *fn, obs_scene_t *) { (*static_cast<decltype(apply) *>(fn))(); }, &apply);
	}
	return true;
}
} // namespace tchurch
