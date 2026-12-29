// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "TchurchCueCamera.hpp"

#include <iterator>
#include <tuple>
#include <utility>

namespace tchurch {

// Resolve again on each click. Mic mute is shared by OBS sources, camera visibility belongs to this shot.
struct HostControls {
	OBSSource mic;
	OBSSceneItem camera;
	bool micBlocked = false, cameraBlocked = false;
	std::vector<OBSSource> micInputs;

	bool toggleMic() const
	{
		if (!mic || obs_source_removed(mic))
			return false;
		if (obs_source_muted(mic)) {
			obs_source_set_muted(mic, false);
		} else {
			// Old guided layouts may contain two captures of the same device. Never leave a second
			// path live when muting, or enable both copies and double the signal on unmute.
			for (const auto &input : micInputs)
				if (!obs_source_removed(input) && !obs_source_muted(input))
					obs_source_set_muted(input, true);
		}
		return true;
	}

	bool toggleCamera() const
	{
		return camera && obs_sceneitem_get_scene(camera) && !obs_source_removed(obs_sceneitem_get_source(camera)) &&
		       obs_sceneitem_set_visible(camera, !obs_sceneitem_visible(camera));
	}
};

inline HostControls hostControls(obs_scene_t *scene, const char *deviceUID = nullptr)
{
	if (!scene || obs_source_removed(obs_scene_get_source(scene)))
		return {};

	struct Scan {
		explicit Scan(const char *uid) : device(uid) {}
		const char *device;
		HostControls result;
		std::tuple<bool, bool, int64_t, bool> best;
		bool ranked = false, hasCue = false;
		std::vector<OBSScene> nested;

		static bool guest(obs_data_t *meta)
		{
			return *obs_data_get_string(meta, "tchurch_lobby_guest_id") ||
			       *obs_data_get_string(meta, "tchurch_guest_mode") ||
			       *obs_data_get_string(meta, "tchurch_guest_owner_uuid");
		}

		static bool permitted(obs_sceneitem_t *item, bool audio)
		{
			OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
			const char *role = obs_data_get_string(data, "tchurch_role");
			return (!*role || !strcmp(role, "person") || (audio && !strcmp(role, "keep"))) &&
			       !guest(data) && !obs_data_get_bool(data, "tchurch_layout_hidden") &&
			       !obs_data_get_bool(data, "tchurch_background") &&
			       !obs_data_get_bool(data, "tchurch_service_overlay");
		}

		void microphone(obs_source_t *source, obs_sceneitem_t *item = nullptr)
		{
			const auto *kind = source ? obs_source_get_unversioned_id(source) : nullptr;
			if (!kind || strcmp(kind, "wasapi_input_capture") || obs_source_removed(source) ||
			    !(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO))
				return;
			result.micBlocked = true;
			OBSDataAutoRelease data = obs_source_get_private_settings(source);
			if (guest(data) || (item && (!obs_sceneitem_visible(item) || !permitted(item, true))))
				return;
			auto &inputs = result.micInputs;
			if (std::none_of(inputs.begin(), inputs.end(), [source](const auto &s) { return s.Get() == source; }))
				inputs.emplace_back(source);
		}

		void resolveMic()
		{
			const auto &inputs = result.micInputs;
			if (inputs.empty())
				return;
			if (inputs.size() > 1) {
				OBSDataAutoRelease first = obs_source_get_settings(inputs.front());
				const char *uid = obs_data_get_string(first, "device_id");
				for (size_t i = 1; i < inputs.size(); ++i) {
					OBSDataAutoRelease next = obs_source_get_settings(inputs[i]);
					if (!*uid || strcmp(uid, obs_data_get_string(next, "device_id")))
						return; // Distinct mics require an explicit mixer choice.
				}
			}
			result.mic = inputs.front();
			for (const auto &input : inputs)
				if (!obs_source_muted(input)) {
					result.mic = input;
					break;
				}
			result.micBlocked = false;
		}

		void considerCamera(obs_sceneitem_t *item, obs_source_t *source, bool cue)
		{
			result.cameraBlocked = true;
			OBSDataAutoRelease data = obs_source_get_private_settings(source);
			if (!permitted(item, false) || guest(data) || !(obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO))
				return;
			OBSDataAutoRelease meta = obs_sceneitem_get_private_settings(item);
			const int64_t priority = obs_data_get_int(meta, "tchurch_priority");
			// Keep the selection stable across hide/show. The old direct reference in a cue is parked.
			const bool personal = device && *device && cue_camera_detail::device(source) == device;
			const auto rank = std::make_tuple(cue, personal, priority > 0 ? -priority : INT64_MIN,
							  !strcmp(obs_data_get_string(meta, "tchurch_role"), "person"));
			if (!ranked || rank > best) {
				best = rank;
				ranked = true;
				result.camera = item;
			} else if (rank == best) {
				result.camera = nullptr;
			}
		}

		void visit(obs_sceneitem_t *item, bool top)
		{
			auto *source = obs_sceneitem_get_source(item);
			if (!source || obs_source_removed(source))
				return;
			if (cue_camera_detail::camera(source)) {
				if (top)
					considerCamera(item, source, false);
				else
					result.cameraBlocked = true;
				return;
			}
			auto *child = obs_group_or_scene_from_source(source);
			if (!child) {
				microphone(source, item);
				return;
			}
			const bool group = top && obs_sceneitem_is_group(item);
			const auto &cues = cue_camera_detail::cues;
			const auto *name = group ? obs_source_get_name(source) : nullptr;
			const bool cue = name && std::any_of(std::begin(cues), std::end(cues), [name](const auto &c) {
				return !strcmp(name, c.group);
			});
			hasCue |= cue;
			OBSDataAutoRelease meta = obs_source_get_private_settings(source);
			if (guest(meta))
				return;
			// Only a camera-only group may be switched as a unit. Never change the contents of a
			// shared scene/group, nor expose other layers when bringing a blurred cue back.
			if (group) {
				OBSSceneItem single;
				obs_scene_enum_items(child, [](obs_scene_t *, obs_sceneitem_t *entry, void *p) {
					auto &only = *static_cast<OBSSceneItem *>(p);
					if (only) {
						only = nullptr;
						return false;
					}
					only = entry;
					return true;
				}, &single);
				auto *camera = single ? obs_sceneitem_get_source(single) : nullptr;
				if (cue_camera_detail::camera(camera) && !obs_source_removed(camera)) {
					result.cameraBlocked = true;
					if (obs_sceneitem_visible(single) && permitted(single, false))
						considerCamera(item, camera, cue);
					return;
				}
			}
			if (obs_sceneitem_visible(item) && permitted(item, true))
				cue_camera_detail::appendScene(nested, child);
		}
	} scan(deviceUID);

	// The first two OBS audio channels are desktop outputs. Only 3–6 are Mic/Aux slots.
	for (uint32_t channel = 3; channel <= 6; ++channel) {
		OBSSourceAutoRelease input = obs_get_output_source(channel);
		scan.microphone(input);
	}
	scan.nested.emplace_back(scene);
	for (size_t i = 0; i < scan.nested.size(); ++i) {
		auto visit = [&](obs_sceneitem_t *item) { scan.visit(item, i == 0); };
		obs_scene_enum_items(scan.nested[i], [](obs_scene_t *, obs_sceneitem_t *item, void *p) {
			(*static_cast<decltype(visit) *>(p))(item);
			return true;
		}, &visit);
	}
	scan.resolveMic();
	// Never reveal the old sharp camera if the cue group is parked, empty, mixed or offline.
	if (scan.hasCue && !std::get<0>(scan.best)) {
		scan.result.camera = nullptr;
		scan.result.cameraBlocked = true;
	}
	if (scan.result.camera)
		scan.result.cameraBlocked = false;
	return std::move(scan.result);
}

} // namespace tchurch
