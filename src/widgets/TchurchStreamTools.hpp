// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "TchurchOverlayOrder.hpp"
#include <obs.hpp>
#include <graphics/vec2.h>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <cstring>

namespace tchurch {
enum class StreamTool { Animations, Weezyx };
enum class StreamToolStatus { Connected, NeedsUrl, InvalidUrl, Failed };
struct StreamToolResult {
	StreamToolStatus status;
	bool sceneChanged;
	QString message;
};


namespace stream_tool_detail {
inline bool hasSession(const QUrl &url)
{
	const auto sessions = QUrlQuery(url).allQueryItemValues(QStringLiteral("session"), QUrl::FullyDecoded);
	static const QRegularExpression safe(QStringLiteral("\\A[A-Za-z0-9_-]{3,128}\\z"));
	return sessions.size() == 1 && safe.match(sessions.first()).hasMatch();
}

inline bool safeDisplayOptions(const QUrl &url)
{
	// Hosted overlays can accept custom scripts, styles and relay endpoints. Only ordinary display and
	// first-party transport options are needed here; never send the room ID to a caller-selected host.
	static const QStringList flags{"server", "server2", "server3", "transparent", "darkmode", "lightmode",
				       "hidedupes", "hidereplies", "hidebots", "membersonly", "floatup", "burst"};
	static const QStringList styles{"align", "layout", "limit", "scale", "speed", "duration", "max", "chroma",
					"pagebg", "pagebackground", "dockbg", "in", "out", "inchan", "outchan",
					"label", "theme", "v", "id", "t"};
	static const QRegularExpression scalar(QStringLiteral("\\A[A-Za-z0-9_ .#-]{0,100}\\z"));
	const auto options = QUrlQuery(url).queryItems(QUrl::FullyDecoded);
	for (const auto &option : options) {
		const auto &key = option.first;
		const auto &value = option.second;
		if (key == "session") continue;
		if (key == "password" && value.size() <= 128) continue;
		if (flags.contains(key) && (value.isEmpty() || value == "true" || value == "false" || value == "1" || value == "0")) continue;
		if (styles.contains(key) && scalar.match(value).hasMatch()) continue;
		return false;
	}
	return true;
}

inline bool trustedOverlay(const QUrl &url, StreamTool tool, bool existing)
{
	if (!url.isValid() || !url.userInfo().isEmpty() || url.hasFragment() || url.port() != -1)
		return false;
	const auto path = url.path(QUrl::FullyEncoded);
	if (tool == StreamTool::Weezyx) {
		static const QRegularExpression launch(QStringLiteral("\\A/[A-Za-z0-9_-]{1,200}/launch/?\\z"));
		return url.scheme() == "https" && url.host() == "run.weezyx.com" && !url.hasQuery() && launch.match(path).hasMatch();
	}
	(void)existing;
	static const QStringList overlays{"/reactions.html", "/emotes.html", "/confetti.html", "/stickers.html",
					  "/actions.html", "/gif.html", "/content.html", "/hype.html", "/multi-alerts.html",
					  "/featured.html", "/samplefeatured.html", "/overlays/view.html"};
	return url.scheme() == "https" && url.host() == "socialstream.ninja" && overlays.contains(path) && hasSession(url) && safeDisplayOptions(url);
}

inline QUrl sourceUrl(obs_source_t *source)
{
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	const bool local = obs_data_get_bool(settings, "is_local_file");
	const auto address = QString::fromUtf8(obs_data_get_string(settings, local ? "local_file" : "url"));
	if (address.isEmpty() || address.size() > 8192)
		return {};
	if (local && QDir::isAbsolutePath(address)) {
		const auto query = address.indexOf('?');
		if (query < 0) return {};
		QUrl url = QUrl::fromLocalFile(address.left(query));
		url.setQuery(address.mid(query + 1), QUrl::StrictMode);
		return url;
	}
	return QUrl(address, QUrl::StrictMode);
}

struct Lookup {
	StreamTool tool;
	obs_scene_t *scene;
	QUrl requested;
	OBSSource best;
	QUrl bestUrl;
	int bestScore = -1;
	bool ambiguous = false;

	static bool visit(void *context, obs_source_t *source)
	{
		auto &lookup = *static_cast<Lookup *>(context);
		if (obs_source_removed(source) || strcmp(obs_source_get_unversioned_id(source), "browser_source") != 0)
			return true;
		const QUrl url = sourceUrl(source);
		if (!trustedOverlay(url, lookup.tool, true) || (!lookup.requested.isEmpty() && url != lookup.requested))
			return true;
		const auto *name = obs_source_get_name(source);
		const int score = (obs_scene_find_source(lookup.scene, name) ? 8 : 0) +
				  (url.isLocalFile() ? 4 : 0) + (obs_source_active(source) ? 2 : 0) +
				  (strcmp(name, lookup.tool == StreamTool::Weezyx ? "Navegador" :
						"Marco, chat y Super Chats · Tchurch") == 0 ? 1 : 0);
		if (score > lookup.bestScore) {
			lookup.best = source;
			lookup.bestUrl = url;
			lookup.bestScore = score;
			lookup.ambiguous = false;
		} else if (score == lookup.bestScore && url != lookup.bestUrl) {
			lookup.ambiguous = true;
		}
		return true;
	}
};

inline void reloadBrowser(obs_source_t *source)
{
	auto *properties = obs_source_properties(source);
	if (!properties) return;
	if (auto *reload = obs_properties_get(properties, "refreshnocache"))
		obs_property_button_clicked(reload, source);
	obs_properties_destroy(properties);
}

inline bool routeWeezyx(obs_source_t *source)
{
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	bool changed = !obs_data_get_bool(settings, "reroute_audio");
	if (changed) {
		OBSDataAutoRelease audio = obs_data_create();
		obs_data_set_bool(audio, "reroute_audio", true);
		obs_source_update(source, audio);
	}
	const uint32_t tracks = obs_source_get_audio_mixers(source);
	if (!(tracks & 1u)) {
		obs_source_set_audio_mixers(source, tracks | 1u);
		changed = true;
	}
	if (obs_source_muted(source)) {
		obs_source_set_muted(source, false);
		changed = true;
	}
	return changed;
}

// The same active receiver can be inherited through a nested scene. Do not add a second reference or
// mutate a shared child behind the operator's back. A hidden branch can receive its own direct item.
enum class Inherited { None, Visual, AudioOnly };
inline Inherited visibleInside(obs_scene_t *scene, obs_source_t *target)
{
	struct Scan { obs_source_t *source; Inherited found = Inherited::None; } scan{target};
	obs_scene_enum_items(scene, [](obs_scene_t *, obs_sceneitem_t *item, void *raw) {
		auto &s = *static_cast<Scan *>(raw);
		if (!obs_sceneitem_visible(item)) return true;
		auto *child = obs_sceneitem_get_source(item);
		Inherited result = Inherited::None;
		if (child == s.source) {
			OBSDataAutoRelease meta = obs_sceneitem_get_private_settings(item);
			vec2 pos;
			obs_sceneitem_get_pos(item, &pos);
			result = obs_data_get_bool(meta, "tchurch_audio_file") && pos.x >= 8192.f ?
				Inherited::AudioOnly : Inherited::Visual;
		} else if (auto *nested = obs_group_or_scene_from_source(child)) {
			result = visibleInside(nested, s.source);
		}
		if (result != Inherited::None) s.found = result;
		return s.found != Inherited::Visual;
	}, &scan);
	return scan.found;
}

inline void fitFull(obs_sceneitem_t *item)
{
	obs_video_info info{};
	if (!obs_get_video_info(&info) || !info.base_width || !info.base_height) return;
	vec2 bounds;
	vec2_set(&bounds, float(info.base_width), float(info.base_height));
	obs_sceneitem_set_alignment(item, OBS_ALIGN_TOP | OBS_ALIGN_LEFT);
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds(item, &bounds);
}
} // namespace stream_tool_detail

// Call on the frontend thread, on explicit operator action. The caller owns the scene undo scope.
inline StreamToolResult connectStreamTool(obs_scene_t *edited, StreamTool tool, const QString &launchUrl = {})
{
	using namespace stream_tool_detail;
	const bool audio = tool == StreamTool::Weezyx;
	if (!edited || obs_source_removed(obs_scene_get_source(edited)))
		return {StreamToolStatus::Failed, false, QStringLiteral("Vuelve a seleccionar una escena.")};
	const auto address = launchUrl.trimmed();
	QUrl requested;
	if (!address.isEmpty()) {
		requested = QUrl(address, QUrl::StrictMode);
		if (address.size() > 8192 || !trustedOverlay(requested, tool, false))
			return {StreamToolStatus::InvalidUrl, false, audio ?
				QStringLiteral("Pega el enlace privado de lanzamiento de Weezyx.") :
				QStringLiteral("Pega un enlace de animaciones de socialstream.ninja con su sesión.")};
	}
	Lookup lookup{tool, edited, requested, {}, {}, -1, false};
	obs_enum_sources(Lookup::visit, &lookup);
	OBSSource source = lookup.best;
	bool created = false;
	if (lookup.ambiguous || !source) {
		if (requested.isEmpty()) {
			return {StreamToolStatus::NeedsUrl, false, audio ?
				QStringLiteral("Pega el enlace privado de lanzamiento de Weezyx.") :
				QStringLiteral("Pega el enlace de tu overlay de animaciones de Social Stream Ninja.")};
		}
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "url", requested.toEncoded().constData());
		obs_data_set_int(settings, "width", audio ? 640 : 1920);
		obs_data_set_int(settings, "height", audio ? 360 : 1080);
		obs_data_set_bool(settings, "shutdown", true);
		obs_data_set_bool(settings, "reroute_audio", true);
		obs_data_set_int(settings, "webpage_control_level", 0);
		OBSSourceAutoRelease made = obs_source_create("browser_source",
			audio ? "Weezyx · Notas de audio" : "Social Stream Ninja · Animaciones", settings, nullptr);
		if (!made)
			return {StreamToolStatus::Failed, false, QStringLiteral("No se pudo crear la fuente de navegador.")};
		source = made.Get();
		created = true;
	}
	auto *item = obs_scene_find_source(edited, obs_source_get_name(source));
	const auto inherited = item ? Inherited::None : visibleInside(edited, source);
	if (inherited != Inherited::None) {
		if (audio && inherited == Inherited::Visual)
			return {StreamToolStatus::Failed, false, QStringLiteral("Weezyx está visible dentro de otra escena. Abre esa escena y pulsa Conectar Weezyx para dejar solo su audio.")};
		const bool routed = audio && routeWeezyx(source);
		if (!audio) reloadBrowser(source);
		return {StreamToolStatus::Connected, routed, QStringLiteral("La conexión ya está en una escena incluida.")};
	}
	const bool added = !item;
	bool changed = added;
	// The receiver may already be loaded in another scene. Add it and position it in the same scene
	// transaction so an ordinary browser frame cannot appear on Program before it is moved off canvas.
	auto configure = [&] {
		if (added) item = obs_scene_add(edited, source);
		if (!item) return;
		OBSDataAutoRelease meta = obs_sceneitem_get_private_settings(item);
		changed |= !obs_sceneitem_visible(item) || !obs_sceneitem_locked(item) ||
			   strcmp(obs_data_get_string(meta, "tchurch_role"), "keep") != 0 ||
			   obs_data_get_bool(meta, "tchurch_layout_hidden");
		obs_data_set_string(meta, "tchurch_role", "keep");
		obs_data_set_bool(meta, "tchurch_layout_hidden", false);
		if (audio) {
			changed |= !obs_data_get_bool(meta, "tchurch_audio_file");
			obs_data_set_bool(meta, "tchurch_audio_file", true);
			obs_video_info canvas{};
			obs_get_video_info(&canvas);
			vec2 target, previous, bounds;
			obs_sceneitem_get_bounds(item, &bounds);
			vec2_set(&target, float(std::max(8192u, canvas.base_width + 32u)), 0.f);
			obs_sceneitem_get_pos(item, &previous);
			changed |= previous.x != target.x || previous.y != 0.f ||
				   obs_sceneitem_get_alignment(item) != (OBS_ALIGN_TOP | OBS_ALIGN_LEFT) ||
				   obs_sceneitem_get_rot(item) != 0.f || obs_sceneitem_get_bounds_type(item) != OBS_BOUNDS_STRETCH ||
				   bounds.x != 1.f || bounds.y != 1.f;
			vec2_set(&bounds, 1.f, 1.f);
			obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_STRETCH);
			obs_sceneitem_set_bounds(item, &bounds);
			obs_sceneitem_set_alignment(item, OBS_ALIGN_TOP | OBS_ALIGN_LEFT);
			obs_sceneitem_set_rot(item, 0.f);
			obs_sceneitem_set_pos(item, &target);
		} else {
			changed |= !obs_data_get_bool(meta, "tchurch_service_overlay");
			obs_data_set_bool(meta, "tchurch_service_overlay", true);
			if (added) fitFull(item);
		}
		obs_sceneitem_set_locked(item, true);
		obs_sceneitem_set_visible(item, true);
	};
	obs_scene_atomic_update(edited, [](void *opaque, obs_scene_t *) {
		(*static_cast<decltype(configure) *>(opaque))();
	}, &configure);
	if (!item) {
		if (created) obs_source_remove(source);
		return {StreamToolStatus::Failed, false, QStringLiteral("No se pudo conectar la fuente a esta escena.")};
	}
	if (audio) changed |= routeWeezyx(source);
	if (!audio) {
		changed |= keepServiceOverlaysOnTop(edited);
		if (!created) reloadBrowser(source);
	}
	return {StreamToolStatus::Connected, changed, audio ?
		QStringLiteral("Weezyx está conectado al audio de esta escena.") :
		QStringLiteral("Animaciones de Social Stream Ninja conectadas.")};
}
} // namespace tchurch
