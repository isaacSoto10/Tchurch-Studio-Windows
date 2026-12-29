// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace tchurch {
enum class Layout { Solo, Duo, Padded, Grid, Speaker, Side, Strip, Inset, Content, CameraMedia, CamerasMedia };
struct Box {
	float x, y, w, h;
};
inline constexpr Box cameraSlot{0, 0, .64f, 1};
inline constexpr Box mediaSlot{.526f, .035f, .468f, .82f};
inline constexpr Box upperCameraSlot{.02f, .08f, .36f, .40f};
inline constexpr Box lowerCameraSlot{.02f, .52f, .36f, .40f};
inline constexpr Box pairedMediaSlot{.40f, .035f, .58f, .93f};

struct Slot {
	int index;
	Box box;
};
inline std::vector<Slot> plan(Layout mode, const std::vector<int> &people, const std::vector<int> &content, int focus,
			      const std::vector<int> &priority = {})
{
	std::vector<Slot> out;
	std::vector<int> all = priority;
	if (all.empty()) {
		all = people;
		all.insert(all.end(), content.begin(), content.end());
	}
	if (all.empty()) {
		return out;
	}
	const auto has = [&](int n) {
		return std::find(all.begin(), all.end(), n) != all.end();
	};
	const int lead = has(focus) ? focus : all.front();
	const int screen = content.empty() ? all.back() : content.front();
	auto rest = [&](int except) {
		std::vector<int> result;
		for (int n : all) {
			if (n != except) {
				result.push_back(n);
			}
		}
		return result;
	};
	auto grid = [&](const std::vector<int> &entriesToPlace, Box area, int columns, float gap) {
		if (entriesToPlace.empty()) {
			return;
		}
		columns = std::min(columns, int(entriesToPlace.size()));
		const int rows = (int(entriesToPlace.size()) + columns - 1) / columns;
		float w = area.w / columns, h = area.h / rows;
		for (int i = 0; i < int(entriesToPlace.size()); ++i) {
			const int count = std::min(columns, int(entriesToPlace.size()) - (i / columns) * columns);
			const float g = std::min(gap, std::min(w, h) / 8);
			out.push_back({entriesToPlace[i],
				       {area.x + (i % columns + (columns - count) * .5f) * w + g,
					area.y + (i / columns) * h + g, w - 2 * g, h - 2 * g}});
		}
	};
	const Box full{0, 0, 1, 1};
	if (mode == Layout::CameraMedia || mode == Layout::CamerasMedia) {
		// The caller supplies each role in priority order; an explicit selection overrides its own role.
		const auto preferred = [focus](const std::vector<int> &role) {
			return std::find(role.begin(), role.end(), focus) != role.end() ? focus : role.front();
		};
		if (people.empty() && content.empty()) {
			return {};
		}
		if (people.empty()) {
			return {{preferred(content), full}};
		}
		if (!content.empty()) {
			const int first = preferred(people);
			if (mode == Layout::CamerasMedia && people.size() >= 2) {
				const int second = people.front() == first ? people[1] : people.front();
				return {{first, upperCameraSlot}, {second, lowerCameraSlot}, {preferred(content), pairedMediaSlot}};
			}
			return {{first, cameraSlot}, {preferred(content), mediaSlot}};
		}
		mode = mode == Layout::CamerasMedia ? Layout::Duo : Layout::Speaker;
	}
	if (mode == Layout::Content) {
		if (content.empty())
			return {};
		const bool focused = std::find(content.begin(), content.end(), focus) != content.end();
		return {{focused ? focus : screen, full}};
	}
	if (mode == Layout::Solo || all.size() == 1) {
		return {{lead, full}};
	}
	if (mode == Layout::Duo || mode == Layout::Padded) {
		const auto others = rest(lead);
		grid({lead, others.front()}, full, 2, mode == Layout::Padded ? .035f : 0);
	} else if (mode == Layout::Grid) {
		grid(all, full, int(std::ceil(std::sqrt(double(all.size())))), .006f);
	} else if (mode == Layout::Speaker || mode == Layout::Side) {
		const int main = mode == Layout::Side ? screen : lead;
		out.push_back({main, {.005f, .006f, .69f, .988f}});
		const auto others = rest(main);
		grid(others, {.705f, 0, .295f, 1}, std::max(1, int(std::ceil(std::sqrt(double(others.size()) / 3)))),
		     .005f);
	} else if (mode == Layout::Strip) {
		out.push_back({screen, {0, 0, 1, .74f}});
		const auto others = rest(screen);
		grid(others, {0, .745f, 1, .255f}, std::max(1, int(std::ceil(std::sqrt(double(others.size()) * 4)))),
		     .005f);
	} else {
		out.push_back({screen, full});
		out.push_back({lead == screen ? rest(screen).front() : lead, {.66f, .66f, .31f, .31f}});
	}
	return out;
}
} // namespace tchurch
