// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <obs.hpp>
#include <vector>

namespace tchurch {

inline bool isServiceOverlay(obs_sceneitem_t *item)
{
	if (!item)
		return false;
	OBSDataAutoRelease metadata = obs_sceneitem_get_private_settings(item);
	return metadata && obs_data_get_bool(metadata, "tchurch_service_overlay") &&
	       !obs_data_get_bool(metadata, "tchurch_background");
}

// OBS enumerates direct scene items from back to front. Preserve the operator's relative
// order for the content and for the marked overlays, including hidden and locked items.
inline bool keepServiceOverlaysOnTop(obs_scene_t *scene)
{
	if (!scene)
		return false;
	bool changed = false;
	obs_scene_atomic_update(scene, [](void *result, obs_scene_t *lockedScene) {
		struct Order {
			std::vector<obs_sceneitem_t *> content;
			std::vector<obs_sceneitem_t *> overlays;
			bool needsChange = false;
		} order;

		obs_scene_enum_items(lockedScene, [](obs_scene_t *, obs_sceneitem_t *item, void *data) {
			auto &order = *static_cast<Order *>(data);
			if (isServiceOverlay(item)) {
				order.overlays.push_back(item);
			} else {
				order.needsChange |= !order.overlays.empty();
				order.content.push_back(item);
			}
			return true;
		}, &order);

		if (order.needsChange) {
			order.content.insert(order.content.end(), order.overlays.begin(), order.overlays.end());
			*static_cast<bool *>(result) = obs_scene_reorder_items(lockedScene, order.content.data(),
									     order.content.size());
		}
	}, &changed);
	return changed;
}

} // namespace tchurch
