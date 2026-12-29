// SPDX-License-Identifier: GPL-2.0-or-later
#include "TchurchProduction.hpp"
#include "TchurchHostControls.hpp"
#include "TchurchCaptureWindows.hpp"
#include "TchurchCueCamera.hpp"
#include "TchurchBackground.hpp"
#include "TchurchOverlayOrder.hpp"
#include "TchurchQuickMixer.hpp"
#include "TchurchPersonalMusic.hpp"
#include "TchurchPersonalMirror.hpp"
#include <QElapsedTimer>
#include "TchurchPersonalVoice.hpp"
#include "TchurchStage.hpp"
#include "TchurchStreamTools.hpp"
#include "TchurchTransport.hpp"
#include "OBSBasic.hpp"
#include "OBSBasicPreview.hpp"
#include "../tchurch-services/TchurchBroadcastServices.h"
#include <utility/ScreenshotObj.hpp>

#include <obs-frontend-api.h>
#include <util/config-file.h>
#include <util/platform.h>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QPainterPath>
#include <QCoreApplication>
#include <QDir>
#include <QStyle>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QInputDialog>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QFontMetrics>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <numeric>
#include <tuple>
#include <functional>
#include <utility>

extern "C" void tchurch_open_home(void);

namespace {
using namespace tchurch;
QString str(const char *s)
{
	return QString::fromUtf8(s ? s : "");
}
bool outputInUse()
{
	return obs_frontend_streaming_active() || obs_frontend_recording_active() ||
	       obs_frontend_replay_buffer_active() || tchurch_broadcast_active_outputs() > 0;
}
const char *configSection = "TchurchStudio";
QByteArray mirrorDevice;

constexpr struct {
	const char *objectName;
	const char *label;
	const char *sceneName;
} sceneCues[] = {
	{"tcSceneInicio", "Inicio", "Tchurch · Inicio"},
	{"tcSceneCierre", "Cierre", "Tchurch · Cierre"},
};

constexpr char cueReturnKey[] = "tchurch_cue_return_scene";
bool isSceneCue(obs_source_t *source)
{
	return source && std::any_of(std::begin(sceneCues), std::end(sceneCues), [&](const auto &cue) {
		return qstrcmp(obs_source_get_name(source), cue.sceneName) == 0;
	});
}

// Older builds could create a layout from an opening or closing cue. Such a scene
// is a valid manual take, but cannot identify the normal production to return to.
bool isNormalProgram(obs_source_t *source)
{
	if (!source || !obs_scene_from_source(source) || obs_source_removed(source))
		return false;
	QSet<QString> seen;
	OBSSource ancestor(source);
	while (ancestor) {
		const auto uuid = str(obs_source_get_uuid(ancestor));
		if (isSceneCue(ancestor) || seen.contains(uuid))
			return false;
		seen.insert(uuid);
		OBSDataAutoRelease meta = obs_source_get_private_settings(ancestor);
		const auto *base = obs_data_get_string(meta, "tchurch_base_scene");
		if (!*base)
			break;
		OBSSourceAutoRelease next = obs_get_source_by_uuid(base);
		ancestor = next.Get();
	}
	return true;
}

QString distinctName(const QString &base)
{
	QString name = base;
	for (int n = 2;; ++n) {
		OBSSourceAutoRelease used = obs_get_source_by_name(name.toUtf8().constData());
		if (!used) {
			return name;
		}
		name = base + QStringLiteral(" (%1)").arg(n);
	}
}
QString latestType(const char *base)
{
	const char *id, *family;
	for (size_t i = 0; obs_enum_input_types2(i, &id, &family); ++i) {
		if (qstrcmp(family, base) == 0) {
			return str(obs_get_latest_input_type_id(base));
		}
	}
	return {};
}
OBSScene editedScene()
{
	OBSSourceAutoRelease src = obs_frontend_preview_program_mode_active() ? obs_frontend_get_current_preview_scene()
									      : obs_frontend_get_current_scene();
	return OBSScene(obs_scene_from_source(src));
}
struct Item {
	int64_t id, priority;
	QString name, kind, uuid, role;
	bool visible, locked, audio, muted, video, layoutHidden, background;
	bool roomGuest, waitingForSignal;
};
bool guestSignalReady(obs_source_t *source, bool audioOnly)
{
	calldata_t data{};
	const bool received = proc_handler_call(obs_source_get_proc_handler(source), "guest_status", &data);
	const bool ready = received && calldata_bool(&data, audioOnly ? "audio" : "video");
	calldata_free(&data);
	return ready;
}
bool isAudioFile(obs_source_t *source)
{
	if (qstrcmp(obs_source_get_unversioned_id(source), "ffmpeg_source") != 0) {
		return false;
	}
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	if (!obs_data_get_bool(settings, "is_local_file")) {
		return false;
	}
	const auto ext = QFileInfo(str(obs_data_get_string(settings, "local_file"))).suffix().toLower();
	static const QStringList audioExtensions{"wav",  "mp3", "m4a", "aac",  "flac",
						 "aiff", "aif", "ogg", "opus", "wma"};
	return audioExtensions.contains(ext);
}
QVector<Item> sceneItems(obs_scene_t *scene)
{
	QVector<Item> items;
	if (scene) {
		obs_scene_enum_items(
			scene,
			[](obs_scene_t *, obs_sceneitem_t *item, void *opaque) {
				auto *source = obs_sceneitem_get_source(item);
				auto flags = obs_source_get_output_flags(source);
				OBSDataAutoRelease meta = obs_sceneitem_get_private_settings(item);
				OBSDataAutoRelease sourceMeta = obs_source_get_private_settings(source);
				const auto guestMode = str(obs_data_get_string(sourceMeta, "tchurch_guest_mode"));
				const bool roomGuest = qstrcmp(obs_source_get_unversioned_id(source), "tchurch_guest_receiver") == 0 &&
						       *obs_data_get_string(sourceMeta, "tchurch_lobby_guest_id");
				const bool isVisible = obs_sceneitem_visible(item);
				static_cast<QVector<Item> *>(opaque)->push_back(
					{obs_sceneitem_get_id(item), obs_data_get_int(meta, "tchurch_priority"),
					 str(obs_source_get_name(source)),
					 str(obs_source_get_unversioned_id(source)), str(obs_source_get_uuid(source)),
					 str(obs_data_get_string(meta, "tchurch_role")),
					 isVisible, obs_sceneitem_locked(item),
					 bool(flags & OBS_SOURCE_AUDIO), obs_source_muted(source),
					 bool(flags & OBS_SOURCE_VIDEO) && !obs_data_get_bool(meta, "tchurch_audio_file") &&
						 guestMode != "audio" && !isAudioFile(source),
					 obs_data_get_bool(meta, "tchurch_layout_hidden"),
					 obs_data_get_bool(meta, "tchurch_background"), roomGuest,
					 roomGuest && !isVisible && !guestSignalReady(source, guestMode == "audio")});
				return true;
			},
			&items);
	}
	return items;
}
bool keepLayer(const Item &item)
{
	if (!item.video || item.kind.startsWith("text_") || item.kind == "color_source") {
		return true;
	}
	return item.name.startsWith("Rótulo Tchurch") || item.name.startsWith("Comentario Tchurch");
}
bool traySource(const Item &item)
{
	return !item.background && (!keepLayer(item) || (item.audio && !item.video));
}
bool canArrange(const Item &item)
{
	return item.video && !item.locked && !item.background && item.role != "keep" &&
	       !(item.role.isEmpty() && keepLayer(item));
}
std::vector<int> priorityOrder(const QVector<Item> &items)
{
	std::vector<int> indices(items.size());
	std::iota(indices.begin(), indices.end(), 0);
	std::stable_sort(indices.begin(), indices.end(), [&items](int a, int b) {
		const auto left = items[a].priority, right = items[b].priority;
		return left > 0 && (right <= 0 || left < right);
	});
	return indices;
}
bool isPerson(const Item &item)
{
	if (!item.role.isEmpty()) {
		return item.role == "person";
	}
	return item.kind == "tchurch_guest_receiver" || item.kind == "dshow_input" || item.name.startsWith("Invitado", Qt::CaseInsensitive) ||
	       item.name.startsWith("Cámara", Qt::CaseInsensitive);
}
bool isMedia(const Item &item)
{
	return item.role == "content" || isPresentationMediaKind(item.kind.toUtf8().constData());
}
int visiblePeople(const QVector<Item> &items)
{
	return int(std::count_if(items.cbegin(), items.cend(),
				 [](const Item &item) { return item.visible && canArrange(item) && isPerson(item); }));
}
void place(obs_scene_t *scene, obs_sceneitem_t *item, const Box &b, bool fill = false)
{
	auto *canvas = obs_scene_get_source(scene);
	const auto w = obs_source_get_width(canvas), h = obs_source_get_height(canvas);
	if (!w || !h) {
		return;
	}
	obs_transform_info t{};
	obs_sceneitem_get_info2(item, &t);
	t.pos = {b.x * w, b.y * h};
	t.bounds = {b.w * w, b.h * h};
	t.scale = {1, 1};
	t.rot = 0;
	t.alignment = OBS_ALIGN_LEFT | OBS_ALIGN_TOP;
	t.bounds_type = fill ? OBS_BOUNDS_SCALE_OUTER : OBS_BOUNDS_SCALE_INNER;
	t.bounds_alignment = OBS_ALIGN_CENTER;
	t.crop_to_bounds = fill;
	obs_sceneitem_set_info2(item, &t);
	applyPersonalItemOrientation(item, mirrorDevice.constData());
}
void stackMedia(obs_sceneitem_t *camera, obs_sceneitem_t *media)
{
	const auto cameraOrder = obs_sceneitem_get_order_position(camera);
	const auto mediaOrder = obs_sceneitem_get_order_position(media);
	if (mediaOrder != cameraOrder + 1) {
		// Put media above the camera but below the layers that were above it.
		obs_sceneitem_set_order_position(media, mediaOrder < cameraOrder ? cameraOrder : cameraOrder + 1);
	}
}
void setMediaSlot(obs_scene_t *scene, obs_sceneitem_t *item, const Box &box, bool fill, bool retainFraming)
{
	OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
	const char *previous = fill ? "tchurch_camera_framed" : "tchurch_media_framed";
	if (!retainFraming || !obs_data_get_bool(data, previous)) {
		place(scene, item, box, fill);
		obs_data_set_bool(data, previous, true);
	} else {
		// Keep the operator's crop and frame without carrying a reflected content slot onto Program.
		applyPersonalItemOrientation(item, mirrorDevice.constData());
	}
}
void applyCameraLayout(obs_scene_t *scene, Layout mode, const QVector<Item> &items, const std::vector<int> &pool,
		       const std::vector<Slot> &positions, bool retainFraming = false)
{
	QSet<QString> onStage;
	for (auto &slot : positions) {
		const auto &entry = items[slot.index];
		auto *item = obs_scene_find_sceneitem_by_id(scene, entry.id);
		if (mode == Layout::CameraMedia && positions.size() == 2) {
			setMediaSlot(scene, item, slot.box, isPerson(entry), retainFraming);
		} else if (mode == Layout::CamerasMedia && positions.size() > 1 && isPerson(entry)) {
			OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
			if (!retainFraming || !obs_data_get_bool(data, "tchurch_trio_camera_framed")) {
				place(scene, item, slot.box, true);
				obs_data_set_bool(data, "tchurch_trio_camera_framed", true);
			}
		} else {
			place(scene, item, slot.box);
		}
		onStage.insert(entry.uuid);
	}
	if (positions.size() == 2 && (mode == Layout::CameraMedia || mode == Layout::CamerasMedia) &&
	    isPerson(items[positions[0].index]) && !isPerson(items[positions[1].index])) {
		stackMedia(obs_scene_find_sceneitem_by_id(scene, items[positions[0].index].id),
			   obs_scene_find_sceneitem_by_id(scene, items[positions[1].index].id));
	}
	QSet<QString> participating;
	for (const int i : pool) {
		const auto &entry = items[i];
		auto *item = obs_scene_find_sceneitem_by_id(scene, entry.id);
		OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
		const bool visible = std::any_of(positions.begin(), positions.end(), [i](const Slot &slot) {
			return slot.index == i;
		});
		obs_data_set_bool(data, "tchurch_layout_hidden", !visible);
		if (obs_sceneitem_visible(item) != visible) {
			obs_sceneitem_set_visible(item, visible);
		}
		if (isPerson(entry)) {
			participating.insert(entry.uuid);
		}
	}
	for (const auto &entry : items) {
		auto *item = obs_scene_find_sceneitem_by_id(scene, entry.id);
		OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
		const auto owner = str(obs_data_get_string(data, "tchurch_guest_owner_uuid"));
		if (!participating.contains(owner)) {
			continue;
		}
		const bool wasHidden = obs_data_get_bool(data, "tchurch_hidden_guest_label");
		if (!onStage.contains(owner) && obs_sceneitem_visible(item)) {
			obs_data_set_bool(data, "tchurch_hidden_guest_label", true);
			obs_sceneitem_set_visible(item, false);
		} else if (onStage.contains(owner) && wasHidden) {
			obs_data_set_bool(data, "tchurch_hidden_guest_label", false);
			obs_sceneitem_set_visible(item, true);
		}
	}
}
bool contentOnlyScene(obs_scene_t *scene)
{
	OBSDataAutoRelease metadata = obs_source_get_private_settings(obs_scene_get_source(scene));
	return obs_data_get_int(metadata, "tchurch_layout_mode") == int(Layout::Content);
}
bool presentation(const Item &entry)
{
	return canArrange(entry) && isMedia(entry) && !isPerson(entry);
}
constexpr char contentChoice[] = "tchurch_content_choice";

int bestContent(obs_scene_t *scene, const QVector<Item> &items, int64_t preferred, bool allowParked)
{
	OBSDataAutoRelease metadata = obs_source_get_private_settings(obs_scene_get_source(scene));
	const auto last = str(obs_data_get_string(metadata, contentChoice));
	int best = -1;
	std::tuple<bool, bool, bool, bool, bool, bool, int64_t> bestRank{};
	for (int i = 0; i < items.size(); ++i) {
		const auto &entry = items[i];
		if (!presentation(entry) || (!entry.visible && !(allowParked && entry.layoutHidden)))
			continue;
		auto *item = obs_scene_find_sceneitem_by_id(scene, entry.id);
		auto *source = obs_sceneitem_get_source(item);
		const bool play = (obs_source_get_output_flags(source) & OBS_SOURCE_CONTROLLABLE_MEDIA) &&
				  obs_source_media_get_state(source) == OBS_MEDIA_STATE_PLAYING;
		const bool ready = obs_source_get_width(source) > 0 && obs_source_get_height(source) > 0;
		const bool file = entry.kind == "ffmpeg_source" || entry.kind == "image_source" || entry.kind == "vlc_source";
		const auto rank = std::make_tuple(entry.visible, entry.id == preferred, entry.uuid == last && (ready || file),
						  play, ready, file, entry.id);
		if (best < 0 || rank > bestRank) {
			best = i;
			bestRank = rank;
		}
	}
	return best;
}

// Restore saved content layouts and apply a newly shown file in-place. Only managed visual inputs are parked.
bool fitContentOnly(obs_scene_t *scene, int64_t preferred = -1)
{
	if (!contentOnlyScene(scene))
		return false;
	const auto items = sceneItems(scene);
	const int chosen = bestContent(scene, items, preferred, false);
	if (chosen < 0)
		return false;
	auto *item = obs_scene_find_sceneitem_by_id(scene, items[chosen].id);
	auto *canvas = obs_scene_get_source(scene);
	const auto width = obs_source_get_width(canvas), height = obs_source_get_height(canvas);
	if (!width || !height)
		return false;
	std::vector<int> pool;
	for (int i = 0; i < items.size(); ++i)
		if (items[i].visible && (presentation(items[i]) || (canArrange(items[i]) && isPerson(items[i]))))
			pool.push_back(i);
	// A single visible item on scene entry may have framing the operator deliberately saved.
	if (preferred < 0 && pool.size() == 1)
		return false;
	obs_transform_info frame{};
	obs_sceneitem_get_info2(item, &frame);
	const bool full = std::abs(frame.bounds.x - width) < 1 && std::abs(frame.bounds.y - height) < 1 &&
			  std::abs(frame.pos.x) < 1 && std::abs(frame.pos.y) < 1 && frame.bounds_type == OBS_BOUNDS_SCALE_INNER &&
			  !frame.crop_to_bounds && frame.alignment == (OBS_ALIGN_LEFT | OBS_ALIGN_TOP) &&
			  frame.bounds_alignment == OBS_ALIGN_CENTER && frame.rot == 0;
	if (pool.size() == 1 && full)
		return false;
	auto apply = [&] { applyCameraLayout(scene, Layout::Content, items, pool, {{chosen, {0, 0, 1, 1}}}); };
	obs_scene_atomic_update(scene, [](void *p, obs_scene_t *) { (*static_cast<decltype(apply) *>(p))(); }, &apply);
	return true;
}

constexpr auto guestBaseLayout = "tchurch_guest_base_layout";
bool usableGuestLayoutContent(obs_source_t *source, const Item &entry)
{
	if (entry.kind == "tchurch_guest_receiver")
		return guestSignalReady(source, false);
	if (!obs_source_get_width(source) || !obs_source_get_height(source))
		return false;
	if (obs_source_get_output_flags(source) & OBS_SOURCE_CONTROLLABLE_MEDIA) {
		const auto state = obs_source_media_get_state(source);
		return state == OBS_MEDIA_STATE_PLAYING || state == OBS_MEDIA_STATE_PAUSED;
	}
	return true;
}

// Preserve the approved layout where it has room. When another on-stage guest exceeds
// its capacity, use a related layout temporarily and restore the preference on departure.
Layout guestLayout(int requested, size_t people, size_t content)
{
	const Layout byPeople = people > 2 ? Layout::Grid : people == 2 ? Layout::Duo : Layout::Solo;
	const Layout withContent = people > 2 ? Layout::Side : people == 2 ? Layout::CamerasMedia : Layout::CameraMedia;
	if (requested < 0 || requested > int(Layout::CamerasMedia))
		return content ? withContent : byPeople;
	const auto mode = static_cast<Layout>(requested);
	switch (mode) {
	case Layout::Content: return people && content ? withContent : people ? byPeople : mode;
	case Layout::CameraMedia:
	case Layout::CamerasMedia: return content ? withContent : byPeople;
	case Layout::Solo: return people > 1 ? byPeople : mode;
	case Layout::Duo:
	case Layout::Padded:
	case Layout::Inset: return people > 2 ? Layout::Grid : mode;
	default: return mode;
	}
}
bool arrangeVisibleParts(obs_scene_t *scene, bool guestArrival, int64_t preferred)
{
	const auto items = sceneItems(scene);
	std::vector<int> people, content, candidates;
	int focus = -1;
	bool guestChange = guestArrival;
	for (const int i : priorityOrder(items)) {
		const auto &entry = items[i];
		if (!entry.visible || !canArrange(entry))
			continue;
		if (isPerson(entry)) {
			people.push_back(i);
		} else if (isMedia(entry)) {
			auto *source = obs_sceneitem_get_source(obs_scene_find_sceneitem_by_id(scene, entry.id));
			const bool selectedMedia = entry.id == preferred && entry.kind != "tchurch_guest_receiver";
			if (selectedMedia) {
				guestChange = false; // The file-library service also calls the guest-scene helper.
				focus = i;
			}
			if (!guestArrival || selectedMedia || usableGuestLayoutContent(source, entry))
				content.push_back(i);
			else if (entry.kind == "tchurch_guest_receiver")
				continue; // Missing video alone should never cut a staged guest's audio.
		} else {
			continue; // Graphic overlays and audio inputs retain their visibility and framing.
		}
		candidates.push_back(i);
	}
	if ((people.empty() && content.empty()) || (!guestArrival &&
	    (people.empty() || people.size() > 2 || focus < 0)))
		return false;
	OBSDataAutoRelease sceneData = obs_source_get_private_settings(obs_scene_get_source(scene));
	int requested = -1;
	if (guestChange) {
		const char *key = obs_data_has_user_value(sceneData, guestBaseLayout) ? guestBaseLayout : "tchurch_layout_mode";
		if (obs_data_has_user_value(sceneData, key))
			requested = int(obs_data_get_int(sceneData, key));
	}
	if (focus >= 0)
		content = {focus};
	Layout mode = guestLayout(requested, people.size(), content.size());
	if (guestChange && !people.empty() &&
	    (mode == Layout::Solo || ((mode == Layout::Duo || mode == Layout::Padded) && people.size() >= 2))) {
		// Participant layouts give the slots to people first. Keep an on-stage guest screen in the plan.
		content.erase(std::remove_if(content.begin(), content.end(),
					     [&](int i) { return items[i].kind != "tchurch_guest_receiver"; }), content.end());
	}
	if (guestChange && (mode == Layout::CameraMedia || mode == Layout::CamerasMedia)) {
		const auto guest = std::find_if(content.begin(), content.end(),
						[&](int i) { return items[i].kind == "tchurch_guest_receiver"; });
		if (guest != content.end())
			focus = *guest;
	}
	auto positions = plan(mode, people, content, focus);
	if (guestChange && std::any_of(candidates.begin(), candidates.end(), [&](int i) {
		    return items[i].kind == "tchurch_guest_receiver" &&
			   std::none_of(positions.begin(), positions.end(), [i](const Slot &s) { return s.index == i; });
	    })) {
		// A hidden guest scene item also loses its audio in Program.
		mode = Layout::Grid;
		positions = plan(mode, people, content, focus);
	}
	if (positions.empty())
		return false;
	const bool retain = focus >= 0 && (mode == Layout::CameraMedia || mode == Layout::CamerasMedia) &&
			    obs_data_get_int(sceneData, "tchurch_layout_mode") == int(mode);
	auto apply = [&] { applyCameraLayout(scene, mode, items, candidates, positions, retain); };
	obs_scene_atomic_update(scene, [](void *p, obs_scene_t *) { (*static_cast<decltype(apply) *>(p))(); }, &apply);
	if (guestChange)
		obs_data_set_int(sceneData, guestBaseLayout, requested);
	else
		obs_data_unset_user_value(sceneData, guestBaseLayout);
	obs_data_set_int(sceneData, "tchurch_layout_mode", int(mode));
	return true;
}
bool showMediaBesideCamera(obs_scene_t *scene, int64_t shown)
{
	const auto entries = sceneItems(scene);
	const auto selected = std::find_if(entries.cbegin(), entries.cend(), [shown](const Item &e) {
		return e.id == shown && e.visible && presentation(e);
	});
	if (selected == entries.cend())
		return false;
	OBSDataAutoRelease metadata = obs_source_get_private_settings(obs_scene_get_source(scene));
	obs_data_set_string(metadata, contentChoice, selected->uuid.toUtf8().constData());
	if (contentOnlyScene(scene)) {
		fitContentOnly(scene, shown);
		return true;
	}
	return arrangeVisibleParts(scene, false, shown);
}
std::vector<int> cameraOrder(const QVector<Item> &items, std::vector<int> order)
{
	order.erase(std::remove_if(order.begin(), order.end(), [&](int i) {
		const auto &item = items[i];
		return !item.visible || !canArrange(item) || !isPerson(item);
	}), order.end());
	return order;
}
void swapCameraPositions(obs_scene_t *scene, int64_t first, int64_t second)
{
	auto *left = obs_scene_find_sceneitem_by_id(scene, first);
	auto *right = obs_scene_find_sceneitem_by_id(scene, second);
	auto swap = [&] {
		obs_transform_info leftFrame{}, rightFrame{};
		obs_sceneitem_get_info2(left, &leftFrame);
		obs_sceneitem_get_info2(right, &rightFrame);
		obs_sceneitem_set_info2(left, &rightFrame);
		obs_sceneitem_set_info2(right, &leftFrame);
		if (!mirrorDevice.isEmpty()) {
			// Exchange framing, keeping horizontal orientation with its source.
			setItemMirrored(left, leftFrame.scale.x < 0);
			setItemMirrored(right, rightFrame.scale.x < 0);
			applyPersonalItemOrientation(left, mirrorDevice.constData());
			applyPersonalItemOrientation(right, mirrorDevice.constData());
		}
	};
	obs_scene_atomic_update(scene, [](void *p, obs_scene_t *) { (*static_cast<decltype(swap) *>(p))(); }, &swap);
}
void giveOrder(obs_scene_t *scene, const QVector<Item> &entries, const std::vector<int> &order)
{
	for (size_t i = 0; i < order.size(); ++i) {
		auto *item = obs_scene_find_sceneitem_by_id(scene, entries[order[i]].id);
		OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
		obs_data_set_int(data, "tchurch_priority", int64_t(i) + 1);
	}
}
struct LayoutChoice {
	Layout mode;
	const char *label;
	int personalKey = 0;
};
const LayoutChoice choices[] = {{Layout::Solo, "Solo", 1},
				{Layout::Duo, "Dúo", 2},
				{Layout::Padded, "Dúo con margen", 3},
				{Layout::Grid, "Cuadrícula", 4},
				{Layout::Speaker, "Orador destacado", 5},
				{Layout::Side, "Pantalla y participantes", 6},
				{Layout::Strip, "Pantalla y fila inferior"},
				{Layout::Inset, "Cámara en esquina"},
				{Layout::Content, "Solo contenido"},
				{Layout::CameraMedia, "Cámara y contenido", 7},
				{Layout::CamerasMedia, "Dos cámaras + contenido", 8}};

QString layoutToolTip(const LayoutChoice &choice, bool personal)
{
	const QString label =
		choice.mode == Layout::CamerasMedia
			? QStringLiteral("Dos cámaras a la izquierda y el contenido completo a la derecha")
			: QString::fromUtf8(choice.label);
	return personal && choice.personalKey ? QStringLiteral("%1 · Tecla %2").arg(label).arg(choice.personalKey)
					      : label;
}
enum class Glyph {
	Home,
	Camera,
	Mic,
	MicOff,
	Sound,
	Eye,
	EyeOff,
	More,
	Grip,
	Sliders,
	Edit,
	Check,
	Plus,
	Close,
	Expand,
	Record,
	Air,
	Present,
	Agenda,
	Comments,
	Templates,
	Menu,
	CameraOff,
	People,
	Headphones,
	Music,
	Effects,
	Folder,
	Arrow
};
QIcon glyph(Glyph icon, QColor color = QColor("#515465"))
{
	QPixmap pix(48, 48);
	pix.setDevicePixelRatio(2);
	pix.fill(Qt::transparent);
	QPainter p(&pix);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QPen(color, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	auto line = [&](float x, float y, float a, float b) {
		p.drawLine(QPointF(x, y), QPointF(a, b));
	};
	auto box = [&](float x, float y, float w, float h) {
		p.drawRoundedRect(QRectF(x, y, w, h), 2, 2);
	};
	auto dot = [&](float x, float y, float r) {
		p.setBrush(color);
		p.drawEllipse(QPointF(x, y), r, r);
		p.setBrush(Qt::NoBrush);
	};
	switch (icon) {
	case Glyph::Home:
		line(3, 11, 12, 3);
		line(12, 3, 21, 11);
		line(5, 10, 5, 21);
		line(5, 21, 19, 21);
		line(19, 21, 19, 10);
		break;
	case Glyph::Menu:
		for (int y : {6, 12, 18})
			line(3, y, 21, y);
		break;
	case Glyph::Camera:
	case Glyph::CameraOff:
		box(2.5, 6, 12.5, 12);
		line(15, 10, 21, 6.5);
		line(21, 6.5, 21, 17.5);
		line(21, 17.5, 15, 14);
		if (icon == Glyph::CameraOff)
			line(3, 3, 21, 21);
		break;
	case Glyph::People:
		p.drawEllipse(QPointF(9, 7.5), 3.8, 3.8);
		p.drawArc(QRectF(2, 14, 14, 12), 0, 180 * 16);
		line(19, 7, 19, 14);
		line(15.5, 10.5, 22.5, 10.5);
		break;
	case Glyph::Headphones:
		p.drawArc(QRectF(3, 3, 18, 19), 0, 180 * 16);
		box(3, 12, 4.5, 8);
		box(16.5, 12, 4.5, 8);
		break;
	case Glyph::Music:
		line(9, 17.5, 9, 5);
		line(9, 5, 20, 3);
		line(20, 3, 20, 15.5);
		line(9, 8.5, 20, 6.5);
		p.drawEllipse(QPointF(6, 18), 3, 2.5);
		p.drawEllipse(QPointF(17, 16), 3, 2.5);
		break;
	case Glyph::Effects: {
		QPainterPath sparkle;
		sparkle.moveTo(10, 3);
		sparkle.quadTo(11, 11, 18, 12);
		sparkle.quadTo(11, 13, 10, 21);
		sparkle.quadTo(9, 13, 2, 12);
		sparkle.quadTo(9, 11, 10, 3);
		p.drawPath(sparkle);
		line(19, 2, 19, 7);
		line(16.5, 4.5, 21.5, 4.5);
		break;
	}
	case Glyph::Folder: {
		QPainterPath folder;
		folder.moveTo(3, 6);
		folder.quadTo(3, 4, 5, 4);
		folder.lineTo(10, 4);
		folder.lineTo(13, 7);
		folder.lineTo(19, 7);
		folder.quadTo(21, 7, 21, 9);
		folder.lineTo(21, 18);
		folder.quadTo(21, 20, 19, 20);
		folder.lineTo(5, 20);
		folder.quadTo(3, 20, 3, 18);
		folder.closeSubpath();
		p.drawPath(folder);
		break;
	}
	case Glyph::Mic:
	case Glyph::MicOff:
		box(9, 2, 6, 12);
		p.drawArc(QRectF(5.5, 5, 13, 13), 180 * 16, 180 * 16);
		line(12, 18, 12, 21);
		line(8, 21, 16, 21);
		if (icon == Glyph::MicOff) {
			line(3, 3, 21, 21);
		}
		break;
	case Glyph::Sound:
		for (int i = 0; i < 5; ++i) {
			const int h = 3 + (2 - std::abs(i - 2)) * 3;
			line(4 + 4 * i, 12 - h, 4 + 4 * i, 12 + h);
		}
		break;
	case Glyph::Eye:
	case Glyph::EyeOff: {
		QPainterPath eye;
		eye.moveTo(2, 12);
		eye.cubicTo(7, 3, 17, 3, 22, 12);
		eye.cubicTo(17, 21, 7, 21, 2, 12);
		p.drawPath(eye);
		p.drawEllipse(QPointF(12, 12), 2.5, 2.5);
		if (icon == Glyph::EyeOff) {
			line(3, 3, 21, 21);
		}
		break;
	}
	case Glyph::More:
		dot(4, 12, 1.2);
		dot(12, 12, 1.2);
		dot(20, 12, 1.2);
		break;
	case Glyph::Grip:
		for (int y : {5, 12, 19}) {
			dot(8, y, 1.7);
			dot(16, y, 1.7);
		}
		break;
	case Glyph::Sliders:
		line(3, 7, 8, 7);
		line(12, 7, 21, 7);
		line(3, 17, 12, 17);
		line(16, 17, 21, 17);
		p.drawEllipse(QPointF(10, 7), 2, 2);
		p.drawEllipse(QPointF(14, 17), 2, 2);
		break;
	case Glyph::Edit:
		line(4, 17, 16, 5);
		line(4, 17, 3, 21);
		line(3, 21, 7, 20);
		line(7, 20, 19, 8);
		line(16, 5, 19, 8);
		break;
	case Glyph::Check:
		line(4, 12, 9, 17);
		line(9, 17, 20, 6);
		break;
	case Glyph::Plus:
		line(12, 4, 12, 20);
		line(4, 12, 20, 12);
		break;
	case Glyph::Close:
		line(5, 5, 19, 19);
		line(5, 19, 19, 5);
		break;
	case Glyph::Expand:
		line(3, 8, 3, 3);
		line(3, 3, 8, 3);
		line(16, 3, 21, 3);
		line(21, 3, 21, 8);
		line(3, 16, 3, 21);
		line(3, 21, 8, 21);
		line(16, 21, 21, 21);
		line(21, 21, 21, 16);
		break;
	case Glyph::Record:
		dot(12, 12, 5.4);
		break;
	case Glyph::Air:
		dot(12, 9, 1.4);
		p.drawArc(QRectF(6, 3, 12, 13), -45 * 16, 90 * 16);
		p.drawArc(QRectF(6, 3, 12, 13), 135 * 16, 90 * 16);
		line(12, 11, 7, 21);
		line(12, 11, 17, 21);
		break;
	case Glyph::Present:
		box(2, 3, 20, 14);
		line(8, 21, 16, 21);
		line(12, 17, 12, 21);
		line(8, 11, 12, 7);
		line(12, 7, 16, 11);
		line(12, 7, 12, 15);
		break;
	case Glyph::Agenda:
		box(3, 5, 18, 16);
		line(7, 3, 7, 8);
		line(17, 3, 17, 8);
		line(3, 10, 21, 10);
		break;
	case Glyph::Comments: {
		QPainterPath bubble;
		bubble.moveTo(4, 4);
		bubble.lineTo(20, 4);
		bubble.quadTo(22, 4, 22, 6);
		bubble.lineTo(22, 15);
		bubble.quadTo(22, 17, 20, 17);
		bubble.lineTo(10, 17);
		bubble.lineTo(5, 21);
		bubble.lineTo(5, 17);
		bubble.quadTo(2, 17, 2, 15);
		bubble.lineTo(2, 6);
		bubble.quadTo(2, 4, 4, 4);
		p.drawPath(bubble);
		line(7, 9, 17, 9);
		line(7, 12, 13, 12);
		break;
	}
	case Glyph::Templates:
		box(3, 3, 18, 18);
		line(3, 9, 21, 9);
		line(9, 9, 9, 21);
		break;
	case Glyph::Arrow:
		line(9, 5, 16, 12);
		line(16, 12, 9, 19);
		break;
	}
	return QIcon(pix);
}

QIcon layoutIcon(Layout mode)
{
	QIcon icon;
	for (bool selected : {false, true}) {
		QPixmap pix(72, 44);
		pix.setDevicePixelRatio(2);
		pix.fill(Qt::transparent);
		QPainter p(&pix);
		p.setRenderHint(QPainter::Antialiasing);
		const QColor stroke(selected ? "#f8f6ff" : "#51596a"), fill(selected ? "#7768bd" : "#eef0f5");
		p.setPen(QPen(stroke, 1.4));
		p.setBrush(fill);
		for (const auto &entry : plan(mode, {0, 1, 2}, {3}, 0)) {
			const QRectF r(2 + entry.box.x * 32, 2 + entry.box.y * 18, std::max(1.5f, entry.box.w * 32 - 1),
				       std::max(1.5f, entry.box.h * 18 - 1));
			p.drawRoundedRect(r, 1.4, 1.4);
			if (entry.index == 3 && r.width() > 12 && r.height() > 8) {
				QPointF c = r.center();
				QPolygonF triangle;
				triangle << c + QPointF(-2, -2.7) << c + QPointF(2.5, 0) << c + QPointF(-2, 2.7);
				p.setBrush(stroke);
				p.drawPolygon(triangle);
				p.setBrush(fill);
			}
		}
		if (mode == Layout::Solo) {
			p.setBrush(stroke);
			p.drawEllipse(QPointF(17, 8.5), 1.9, 1.9);
			p.drawRoundedRect(QRectF(13, 12, 8, 3), 1.5, 1.5);
		}
		p.end();
		icon.addPixmap(pix, QIcon::Normal, selected ? QIcon::On : QIcon::Off);
	}
	return icon;
}

// Sample the actual source into normal Qt paint widgets. Native child NSViews can cover
// adjacent accessible controls when the collection/dock geometry changes on Windows.
class Thumbnail final : public QWidget {
	OBSWeakSource weak;
	QImage frame;
	QPushButton *hitTarget;
	void resizeEvent(QResizeEvent *) override { hitTarget->setGeometry(rect()); }
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), QColor("#1b1d24"));
		const bool connecting = hitTarget->property("guestWaiting").toBool();
		if (!frame.isNull() && !connecting) {
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			QRect fitted(QPoint(), frame.size().scaled(size(), Qt::KeepAspectRatio));
			fitted.moveCenter(rect().center());
			p.drawImage(fitted, frame);
		} else {
			p.setPen(QColor("#c3bed2"));
			p.drawText(rect(), Qt::AlignCenter,
				   connecting ? QStringLiteral("Conectando…") : QStringLiteral("Sin vista previa"));
		}
		if (!hitTarget->property("onStage").toBool()) {
			p.fillRect(rect(), QColor(21, 21, 32, 52));
		}
	}

public:
	Thumbnail(obs_source_t *s, QWidget *parent, int height, std::function<void()> toggle)
		: QWidget(parent), weak(OBSGetWeakRef(s)), hitTarget(new QPushButton(this))
	{
		setFixedHeight(height);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		hitTarget->setObjectName("tcThumbnail");
		hitTarget->setFlat(true);
		hitTarget->setAutoDefault(false);
		hitTarget->setFocusPolicy(Qt::StrongFocus);
		hitTarget->setCursor(Qt::PointingHandCursor);
		hitTarget->setGeometry(rect());
		connect(hitTarget, &QPushButton::clicked, this, std::move(toggle));
		obs_source_inc_showing(s);
	}
	QPushButton *control() const { return hitTarget; }
	~Thumbnail() override
	{
		OBSSource src = OBSGetStrongRef(weak);
		if (src) {
			obs_source_dec_showing(src);
		}
	}
	OBSSource source() const { return OBSGetStrongRef(weak); }
	void showFrame(const QImage &image)
	{
		frame = image;
		update();
	}
};

class ThumbnailPump final : public QObject {
	QVector<QPointer<Thumbnail>> tiles;
	QPointer<ScreenshotObj> pending;
	int index = 0;
	void sample()
	{
		if (pending || tiles.isEmpty()) {
			return;
		}
		for (int attempt = 0; attempt < tiles.size(); ++attempt) {
			if (index >= tiles.size()) {
				index = 0;
			}
			auto tile = tiles[index++];
			if (!tile || !tile->isVisible() || tile->window()->isMinimized() || tile->visibleRegion().isEmpty()) {
				continue;
			}
			auto source = tile->source();
			if (!source || obs_source_removed(source) || !obs_source_get_width(source) ||
			    !obs_source_get_height(source)) {
				continue;
			}
			auto job = new ScreenshotObj(source);
			job->setSaveToFile(false);
			job->setSize(256, 144);
			job->setParent(this);
			pending = job;
			connect(job, &ScreenshotObj::imageReady, tile, [tile](const QImage &image) {
				if (tile) {
					tile->showFrame(image);
				}
			});
			break;
		}
	}

public:
	explicit ThumbnailPump(QObject *parent) : QObject(parent)
	{
		auto t = new QTimer(this);
		t->setInterval(135);
		connect(t, &QTimer::timeout, this, [this] { sample(); });
		t->start();
	}
	void add(Thumbnail *tile) { tiles.push_back(tile); }
	void reset(bool shutdown)
	{
		tiles.clear();
		index = 0;
		// On ordinary changes the in-flight OBS reader completes/self-releases and
		// Qt drops its signal to the old tile. Flush before the engine is torn down.
		if (shutdown && pending) {
			obs_queue_task(
				OBS_TASK_GRAPHICS,
				[](void *p) {
					static_cast<ScreenshotObj *>(p)->setStage(ScreenshotObj::Stage::Finished);
				},
				pending.data(), true);
			delete pending.data();
		}
	}
};

class SourceStrip final : public QWidget {
	QScrollArea *scroll;
	QHBoxLayout *cards;
	QWidget *marker;
	QTimer edgeScroll;
	QPoint dragPoint;
	int sourceIndex = -1;

	int slotAt(int x) const
	{
		for (int i = 0; i < cards->count(); ++i) {
			if (x < cards->itemAt(i)->geometry().center().x()) {
				return i;
			}
		}
		return cards->count();
	}
	bool inside(const QPoint &point) const
	{
		return scroll->viewport()->rect().contains(scroll->viewport()->mapFromGlobal(point));
	}
	void drawInsertionMark()
	{
		if (!inside(dragPoint) || !cards->count()) {
			marker->hide();
			return;
		}
		const int index = slotAt(mapFromGlobal(dragPoint).x());
		if (index == sourceIndex || index == sourceIndex + 1) {
			marker->hide();
			return;
		}
		const bool atEnd = index == cards->count();
		const auto bounds = cards->itemAt(atEnd ? index - 1 : index)->geometry();
		marker->setGeometry(atEnd ? bounds.right() + 4 : std::max(0, bounds.left() - 5), bounds.top() + 3, 3,
				    bounds.height() - 6);
		marker->show();
		marker->raise();
	}

public:
	SourceStrip(QScrollArea *area, QHBoxLayout *tiles) : scroll(area), cards(tiles), marker(new QWidget(this))
	{
		marker->setAttribute(Qt::WA_TransparentForMouseEvents);
		marker->setStyleSheet("background:#6857b6;border-radius:1px;");
		marker->hide();
		edgeScroll.setInterval(30);
		connect(&edgeScroll, &QTimer::timeout, this, [this] {
			if (!inside(dragPoint)) {
				return;
			}
			const auto point = scroll->viewport()->mapFromGlobal(dragPoint);
			const int step = point.x() < 32 ? -13 : point.x() > scroll->viewport()->width() - 32 ? 13 : 0;
			auto *bar = scroll->horizontalScrollBar();
			bar->setValue(bar->value() + step);
			drawInsertionMark();
		});
	}
	bool dragging() const { return sourceIndex >= 0; }
	void beginDrag(int index)
	{
		sourceIndex = index;
		edgeScroll.start();
	}
	void updateDrag(const QPoint &point)
	{
		dragPoint = point;
		drawInsertionMark();
	}
	void cancelDrag()
	{
		edgeScroll.stop();
		marker->hide();
		sourceIndex = -1;
	}
	int endDrag(const QPoint &point)
	{
		const int slot = inside(point) ? slotAt(mapFromGlobal(point).x()) : -1;
		cancelDrag();
		return slot;
	}
};

class SourceGrip final : public QPushButton {
	SourceStrip *strip;
	const int index;
	const std::function<void(int)> moveTo;
	QPoint start;
	bool wasDragged = false;

	void mousePressEvent(QMouseEvent *event) override
	{
		start = event->globalPosition().toPoint();
		wasDragged = false;
		QPushButton::mousePressEvent(event);
	}
	void mouseMoveEvent(QMouseEvent *event) override
	{
		if (!(event->buttons() & Qt::LeftButton)) {
			QPushButton::mouseMoveEvent(event);
			return;
		}
		const auto point = event->globalPosition().toPoint();
		if (!wasDragged && (point - start).manhattanLength() >= QApplication::startDragDistance()) {
			wasDragged = true;
			setDown(false);
			setCursor(Qt::ClosedHandCursor);
			strip->beginDrag(index);
		}
		if (strip->dragging()) {
			strip->updateDrag(point);
		}
	}
	void mouseReleaseEvent(QMouseEvent *event) override
	{
		if (!wasDragged || event->button() != Qt::LeftButton) {
			QPushButton::mouseReleaseEvent(event);
			return;
		}
		setCursor(Qt::OpenHandCursor);
		if (strip->dragging()) {
			const int slot = strip->endDrag(event->globalPosition().toPoint());
			if (slot >= 0) {
				moveTo(slot);
			}
		}
	}
	void keyPressEvent(QKeyEvent *event) override
	{
		if (event->key() == Qt::Key_Escape && strip->dragging()) {
			strip->cancelDrag();
			setCursor(Qt::OpenHandCursor);
			return;
		}
		QPushButton::keyPressEvent(event);
	}

public:
	SourceGrip(SourceStrip *owner, int position, std::function<void(int)> move)
		: strip(owner), index(position), moveTo(std::move(move))
	{
	}
};

struct TileView {
	int64_t id;
	QWidget *card;
	QLabel *stageBadge;
	QLabel *signal;
	QPushButton *visibility, *mute, *preview;
	bool shown, muted, selected, waiting;
	void updateGuestSignal(obs_source_t *source) const
	{
		if (!signal)
			return;
		calldata_t stats{};
		const bool available = source && proc_handler_call(obs_source_get_proc_handler(source), "guest_video_stats", &stats);
		const auto width = calldata_int(&stats, "width");
		const auto height = calldata_int(&stats, "height");
		const auto fps = calldata_float(&stats, "fps");
		calldata_free(&stats);
		if (!available || width <= 0 || height <= 0 || !(fps > 0 && fps <= 60)) {
			signal->hide();
			return;
		}
		signal->setText(QStringLiteral("%1 × %2 · %3 fps").arg(width).arg(height).arg(qRound(fps)));
		signal->adjustSize();
		signal->show();
	}
	static void syncBadge(QLabel *badge, const Item &item)
	{
		badge->setVisible(item.roomGuest);
		if (!item.roomGuest)
			return;
		badge->setText(item.waitingForSignal ? "Conectando" : item.visible ? "En escena" : "Fuera de escena");
		badge->setProperty("visibleSource", item.visible);
		badge->style()->unpolish(badge);
		badge->style()->polish(badge);
		badge->adjustSize();
	}
	static void syncPreview(QPushButton *preview, const Item &item)
	{
		const auto label = (item.waitingForSignal ? "Conectando a "
				    : item.visible      ? "Ocultar del escenario "
							: "Mostrar en el escenario ") +
				   item.name;
		preview->setAccessibleName(label);
		preview->setToolTip(label);
		preview->setProperty("onStage", item.visible);
		preview->setProperty("guestWaiting", item.waitingForSignal);
		preview->setEnabled(!item.waitingForSignal);
		preview->update();
		preview->parentWidget()->update();
	}
	static void syncVisibility(QPushButton *button, const Item &item)
	{
		const auto label = (item.waitingForSignal ? "Conectando a "
				    : item.visible      ? "Ocultar "
							: "Mostrar ") +
				   item.name;
		button->setIcon(glyph(item.visible ? Glyph::Eye : Glyph::EyeOff,
				      item.visible ? QColor("#10795f") : QColor("#6b6f83")));
		button->setToolTip(label);
		button->setAccessibleName(label);
		button->setEnabled(!item.waitingForSignal);
	}
	void sync(const Item &source, bool isSelected)
	{
		auto property = [](QWidget *widget, const char *key, bool value) {
			widget->setProperty(key, value);
			widget->style()->unpolish(widget);
			widget->style()->polish(widget);
			widget->update();
		};
		if (selected != isSelected) {
			selected = isSelected;
			property(card, "selected", selected);
		}
		if (shown != source.visible || waiting != source.waitingForSignal) {
			shown = source.visible;
			waiting = source.waitingForSignal;
			property(card, "onStage", shown);
			syncPreview(preview, source);
			syncBadge(stageBadge, source);
			syncVisibility(visibility, source);
		}
		if (mute && muted != source.muted) {
			muted = source.muted;
			mute->setIcon(glyph(muted ? Glyph::MicOff : Glyph::Mic,
					    muted ? QColor("#a33951") : QColor("#52586a")));
			const auto label = (muted ? "Activar audio de " : "Silenciar ") + source.name;
			mute->setToolTip(label);
			mute->setAccessibleName(label);
			if (!source.video) {
				preview->setIcon(glyph(muted ? Glyph::MicOff : Glyph::Sound, QColor("#75689d")));
			}
		}
	}
};

class Desk final : public QObject {
	OBSBasic *main;
	OBSBasicPreview *preview;
	QDockWidget *dock;
	QWidget *head, *stageTools, *tray, *audioPanel, *controlBar;
	QScrollArea *rail;
	QToolButton *hostMic, *hostCamera, *chatAction, *mixerAction;
	QPushButton *toolsToggle, *homeButton, *destinationsAction;
	Transport *transport;
	QuickMixer *quickMixer;
	QLabel *status, *previewName, *empty;
	QPushButton *record, *stream, *muteSelected, *backgroundButton, *removeBackgroundButton, *removeSourceButton;
	QPushButton *swapCamerasButton, *virtualCamera;
	QPushButton *stageFraming, *sidebarFraming;
	QWidget *personalTools;
	QToolButton *musicButton;
	QPushButton *voiceButton;
	QLabel *personalFeedback;
	QToolButton *designPicker;
	QComboBox *scenePick, *sourcePick;
	QHBoxLayout *cards;
	QScrollArea *trayScroll;
	SourceStrip *sourceStrip;
	QVector<QToolButton *> layoutButtons;
	QToolButton *sceneCueButtons[std::size(sceneCues)]{};
	ThumbnailPump *thumbnailPump = nullptr;
	QVector<TileView> tileViews;
	QSet<QString> trayGuests;
	void updateLayoutControls(obs_source_t *scene)
	{
		OBSDataAutoRelease meta = obs_source_get_private_settings(scene);
		const auto chosen = obs_data_has_user_value(meta, "tchurch_layout_mode")
					    ? obs_data_get_int(meta, "tchurch_layout_mode")
					    : -1;
		QString chosenName;
		for (int i = 0; i < layoutButtons.size(); ++i) {
			auto *b = layoutButtons[i];
			const bool selected = chosen == int(choices[i].mode);
			if (selected)
				chosenName = QString::fromUtf8(choices[i].label);
			designPicker->menu()->actions().at(i)->setChecked(selected);
			if (b->property("layoutActive").isValid() && b->property("layoutActive").toBool() == selected) {
				continue;
			}
			b->setProperty("layoutActive", selected);
			auto description = QString(selected ? "Diseño aplicado" : "Aplicar al escenario");
			if (choices[i].personalKey && !musicButton->isHidden())
				description += QStringLiteral(" · Tecla %1").arg(choices[i].personalKey);
			b->setAccessibleDescription(description);
			b->setIcon(QIcon(layoutIcon(choices[i].mode)
						 .pixmap({29, 19}, QIcon::Normal, selected ? QIcon::On : QIcon::Off)));
			b->style()->unpolish(b);
			b->style()->polish(b);
			b->update();
		}
		designPicker->setAccessibleDescription(chosenName.isEmpty() ? QStringLiteral("Elegir un diseño para el escenario")
									    : QStringLiteral("Diseño actual: %1").arg(chosenName));
	}
	QTimer *timer;
	QElapsedTimer mirrorSweep;
	bool changingCollection = false;
	QTimer *sceneTimer;
	QString nextSceneUuid;
	QString lastNormalProgram;
	QString checkedContentScene;
	QString signature;
	bool guided = false;
	bool framing = false;
	bool legacyContextVisible = false;
	bool legacyZoomVisible = false;
	bool stopped = false;
	struct MixerSources {
		std::vector<OBSSource> inputs;
		QSet<obs_source_t *> sources;
		QSet<obs_scene_t *> scenes;
		void add(obs_source_t *source)
		{
			if (source && (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) && !sources.contains(source)) {
				sources.insert(source);
				inputs.emplace_back(source);
			}
		}
		void visit(obs_scene_t *scene)
		{
			if (!scene || scenes.contains(scene)) {
				return;
			}
			scenes.insert(scene);
			obs_scene_enum_items(
				scene,
				[](obs_scene_t *, obs_sceneitem_t *item, void *opaque) {
					if (isBackground(item)) {
						return true;
					}
					auto &list = *static_cast<MixerSources *>(opaque);
					auto *input = obs_sceneitem_get_source(item);
					if (auto *nested = obs_group_or_scene_from_source(input)) {
						if (obs_sceneitem_visible(item)) {
							list.visit(nested);
						}
					} else {
						list.add(input);
					}
					return true;
				},
				this);
		}
	};
	void syncQuickMixer(obs_scene_t *scene)
	{
		if (audioPanel->isHidden()) {
			return;
		}
		MixerSources inputs;
		OBSSourceAutoRelease music = PersonalMusic::acquireInput();
		inputs.add(music);
		// OBS saves desktop audio on channels 1–2 and four global Mic/Aux inputs on 3–6.
		for (uint32_t channel = 1; channel <= 6; ++channel) {
			OBSSourceAutoRelease input = obs_get_output_source(channel);
			inputs.add(input);
		}
		inputs.visit(scene);
		quickMixer->sync(inputs.inputs, music);
	}
	void showQuickMixer(bool visible)
	{
		audioPanel->setVisible(visible);
		const QSignalBlocker block(mixerAction);
		mixerAction->setChecked(visible);
		if (visible) {
			syncQuickMixer(editedScene());
		} else {
			quickMixer->clear();
		}
	}
	void showNativeMixer()
	{
		if (auto *mixer = main->findChild<QDockWidget *>("mixerDock")) {
			mixer->show();
			mixer->raise();
		}
	}
	void toggleHostInput(bool camera)
	{
		auto scene = editedScene();
		if (!scene || !nextSceneUuid.isEmpty() || changingCollection || stopped)
			return;
		const auto host = hostControls(scene, mirrorDevice.constData());
		if (!camera && host.micBlocked && !host.micInputs.empty()) {
			showQuickMixer(true);
			main->statusBar()->showMessage("Hay varios micrófonos. Elige el que quieras silenciar.", 5000);
			return;
		}
		if ((camera && host.cameraBlocked) || (!camera && host.micBlocked)) {
			main->statusBar()->showMessage("Elige la fuente en su tarjeta para manejarla por separado.", 5000);
			return;
		}
		if (camera && host.camera) {
			const auto before = OBSBasic::BackupScene(scene);
			if (host.toggleCamera())
				saved(scene, before, "Cambiar visibilidad de mi cámara");
		} else if (!camera && host.mic) {
			if (host.toggleMic()) {
				obs_frontend_save();
				refresh();
			}
		} else {
			capture(camera ? Capture::Camera : Capture::Microphone);
		}
	}
	void updateHostInputs(obs_scene_t *scene)
	{
		const auto host = hostControls(scene, mirrorDevice.constData());
		const auto update = [](QToolButton *control, const QString &label, const QString &action, Glyph icon, bool off) {
			if (control->accessibleName() == action)
				return;
			control->setText(label);
			control->setAccessibleName(action);
			control->setToolTip(action);
			control->setIcon(glyph(icon, off ? QColor("#b02d46") : QColor("#2e3345")));
			control->setProperty("off", off);
			control->style()->unpolish(control);
			control->style()->polish(control);
			control->update();
		};
		const bool muted = host.mic && obs_source_muted(host.mic);
		const bool hidden = host.camera && !obs_sceneitem_visible(host.camera);
		const bool hasMics = host.micBlocked && !host.micInputs.empty();
		update(hostMic, hasMics ? "Micrófonos" : host.micBlocked || host.mic ? "Micrófono" : "+ Micrófono",
		       hasMics ? "Elegir micrófono en el mezclador"
			       : host.micBlocked ? "Elegir micrófono en las fuentes"
			       : !host.mic ? "Añadir micrófono…" : muted ? "Activar mi micrófono" : "Silenciar mi micrófono",
		       muted ? Glyph::MicOff : Glyph::Mic, muted);
		update(hostCamera, host.cameraBlocked || host.camera ? "Cámara" : "+ Cámara",
		       host.cameraBlocked ? "Elegir cámara en las fuentes"
			       : !host.camera ? "Añadir cámara…" : hidden ? "Mostrar mi cámara" : "Ocultar mi cámara",
		       hidden ? Glyph::CameraOff : Glyph::Camera, hidden);
	}
	void updateSourceActions(obs_scene_t *scene)
	{
		const auto selected = sourcePick->currentData();
		auto *item = selected.isValid() ? obs_scene_find_sceneitem_by_id(scene, selected.toLongLong()) : nullptr;
		auto *source = item ? obs_sceneitem_get_source(item) : nullptr;
		muteSelected->setEnabled(source && (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO));
		muteSelected->setText(source && obs_source_muted(source) ? "Activar audio de la fuente" :
								      "Silenciar audio de la fuente");
		const bool canRemove = item && !isBackground(item);
		removeSourceButton->setEnabled(canRemove);
		removeSourceButton->setToolTip(canRemove ? "Quitar de la escena: " + str(obs_source_get_name(source)) :
							  "Selecciona el nombre de una fuente para quitarla");
	}
	OBSSource currentPlayback() const
	{
		if (!guided || stopped || main->isMinimized()) {
			return {};
		}
		const auto scene = editedScene();
		if (!scene) {
			return {};
		}
		struct Playback {
			int64_t selected;
			obs_source_t *result = nullptr;
			bool playing = false;
		} playback{sourcePick->currentData().toLongLong()};
		obs_scene_enum_items(
			scene,
			[](obs_scene_t *, obs_sceneitem_t *item, void *context) {
				auto &choice = *static_cast<Playback *>(context);
				auto *source = obs_sceneitem_get_source(item);
				if (!obs_sceneitem_visible(item) || !(obs_source_get_output_flags(source) & OBS_SOURCE_CONTROLLABLE_MEDIA) ||
				    isBackground(item) || obs_source_removed(source)) {
					return true;
				}
				if (obs_sceneitem_get_id(item) == choice.selected) {
					choice.result = source;
					return false;
				}
				const bool playing = obs_source_media_get_state(source) == OBS_MEDIA_STATE_PLAYING;
				if (!choice.result || (playing && !choice.playing)) {
					choice.result = source;
					choice.playing = playing;
				}
				return true;
			},
			&playback);
		return OBSSource(playback.result);
	}
	QPushButton *button(const QString &label, const QString &id, std::function<void()> fn = {})
	{
		auto b = new QPushButton(label);
		b->setObjectName(id);
		b->setCursor(Qt::PointingHandCursor);
		if (fn)
			connect(b, &QPushButton::clicked, this, [fn] { fn(); });
		return b;
	}
	void info(const QString &message) { QMessageBox::information(main, QStringLiteral("Tchurch Studio"), message); }
	void invoke(const char *id)
	{
		if (auto action = main->findChild<QAction *>(QString::fromLatin1(id)); action && action->isEnabled()) {
			action->trigger();
		}
	}
	void saved(OBSScene scene, OBSData before, const QString &name)
	{
		keepServiceOverlaysOnTop(scene);
		main->CreateSceneUndoRedoAction(name, before, OBSBasic::BackupScene(scene));
		obs_frontend_save();
		refresh();
	}
	void connectStreamService(StreamTool tool)
	{
		auto scene = editedScene();
		if (!scene)
			return;

		const bool animations = tool == StreamTool::Animations;
		const QString name = animations ? "Animaciones de Social Stream Ninja" : "Weezyx";
		auto before = OBSBasic::BackupScene(scene);
		auto result = connectStreamTool(scene, tool);
		if (result.status == StreamToolStatus::NeedsUrl) {
			bool accepted = false;
			const QString url = QInputDialog::getText(
				main, "Conectar " + name,
				animations ? "Pega el enlace de la superposición de animaciones de Social Stream Ninja."
					   : "Pega el enlace privado del reproductor de Weezyx.",
				QLineEdit::Password, {}, &accepted);
			if (!accepted || url.trimmed().isEmpty() || scene.Get() != editedScene().Get())
				return;
			before = OBSBasic::BackupScene(scene);
			result = connectStreamTool(scene, tool, url);
		}
		if (result.status != StreamToolStatus::Connected) {
			info(result.message);
			return;
		}
		if (result.sceneChanged) {
			saved(scene, before, "Conectar " + name);
		} else {
			obs_frontend_save();
			refresh();
		}
		main->statusBar()->showMessage(result.message, 6000);
	}
	bool activeScene(obs_scene_t *scene) const
	{
		if (!scene || !outputInUse()) {
			return false;
		}
		OBSSourceAutoRelease program = obs_frontend_get_current_scene();
		auto *s = obs_scene_get_source(scene);
		return program.Get() == s || obs_source_active(s);
	}
	void observeProgram()
	{
		if (changingCollection || stopped)
			return;
		OBSSourceAutoRelease program = obs_frontend_get_current_scene();
		if (isNormalProgram(program)) {
			lastNormalProgram = str(obs_source_get_uuid(program));
		} else if (isSceneCue(program)) {
			OBSDataAutoRelease meta = obs_source_get_private_settings(program);
			const auto stored = str(obs_data_get_string(meta, cueReturnKey));
			if (lastNormalProgram.isEmpty()) {
				lastNormalProgram = stored;
			} else if (lastNormalProgram != stored) {
				obs_data_set_string(meta, cueReturnKey, lastNormalProgram.toUtf8().constData());
				obs_frontend_save();
			}
		}
	}
	OBSScene returnScene() const
	{
		// Match the UUID in this collection, even if its scene was renamed. For older
		// collections first opened on a cue, use only the canonical normal program.
		obs_frontend_source_list list{};
		obs_frontend_get_scenes(&list);
		OBSScene found, fallback;
		for (size_t i = 0; i < list.sources.num; ++i) {
			auto *source = list.sources.array[i];
			if (!lastNormalProgram.isEmpty() && lastNormalProgram == str(obs_source_get_uuid(source)) &&
			    isNormalProgram(source)) {
				found = obs_scene_from_source(source);
				break;
			}
			if (qstrcmp(obs_source_get_name(source), "Tchurch · Programa") == 0 && isNormalProgram(source))
				fallback = obs_scene_from_source(source);
		}
		obs_frontend_source_list_free(&list);
		return found ? found : fallback;
	}
	void applyDesign(Layout mode)
	{
		auto shown = editedScene();
		OBSScene fromCue;
		if (shown && isSceneCue(obs_scene_get_source(shown))) {
			observeProgram();
			fromCue = returnScene();
			if (!fromCue) {
				info("Elige primero la escena con tus cámaras y fuentes en la lista de escenas.");
				return;
			}
		}
		if (mode == Layout::CamerasMedia)
			arrangePair(fromCue);
		else
			arrange(mode, -1, {}, fromCue);
	}
	void switchScene(obs_source_t *source)
	{
		if (!source || obs_source_removed(source) || !obs_scene_from_source(source)) {
			return;
		}
		nextSceneUuid = str(obs_source_get_uuid(source));
		applySceneSwitch();
	}
	void applySceneSwitch()
	{
		if (stopped || nextSceneUuid.isEmpty()) {
			return;
		}

		OBSSourceAutoRelease transition = obs_get_output_source(0);
		if (transition && obs_transition_is_active(transition)) {
			sceneTimer->start();
			return;
		}

		sceneTimer->stop();
		const QString uuid = std::exchange(nextSceneUuid, {});
		OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.toUtf8().constData());
		if (!source || obs_source_removed(source) || !obs_scene_from_source(source)) {
			return;
		}
		bool repaired = fitContentOnly(obs_scene_from_source(source));
		repaired |= mirrorPersonalScene(obs_scene_from_source(source), mirrorDevice.constData());
		repaired |= keepServiceOverlaysOnTop(obs_scene_from_source(source));
		OBSSourceAutoRelease program = obs_frontend_get_current_scene();
		if (source.Get() != program.Get()) {
			obs_frontend_set_current_scene(source);
		}
		if (repaired || source.Get() != program.Get()) {
			obs_frontend_save();
		}
		refresh();
	}
	void chooseScene(int index)
	{
		OBSSourceAutoRelease source = obs_get_source_by_uuid(scenePick->itemData(index).toString().toUtf8().constData());
		switchScene(source);
	}
	void createScene()
	{
		bool accepted = false;
		const auto name = QInputDialog::getText(main, "Nueva escena", "Nombre:", QLineEdit::Normal, "", &accepted).trimmed();
		if (!accepted || name.isEmpty()) {
			return;
		}
		OBSSceneAutoRelease scene = obs_scene_create(distinctName(name).toUtf8().constData());
		if (!scene) {
			info("No se pudo crear la escena.");
			return;
		}
		obs_frontend_save();
		if (!outputInUse()) {
			switchScene(obs_scene_get_source(scene));
		}
		refresh();
	}
	OBSScene duplicate(obs_scene_t *base, const QString &name)
	{
		if (!base) {
			return {};
		}
		OBSSceneAutoRelease dup =
			obs_scene_duplicate(base, distinctName(name).toUtf8().constData(), OBS_SCENE_DUP_REFS);
		if (!dup) {
			info("No se pudo crear la escena.");
			return {};
		}
		mirrorPersonalScene(dup, mirrorDevice.constData());
		return OBSScene(dup.Get());
	}
	OBSScene writable(const OBSScene &expected)
	{
		OBSScene scene = editedScene();
		if (!scene) {
			info("Crea una escena antes de añadir fuentes.");
			return {};
		}
		if (scene.Get() != expected.Get() || !nextSceneUuid.isEmpty()) {
			info("La escena cambió. Vuelve a elegirla antes de añadir la fuente.");
			return {};
		}
		if (!activeScene(scene)) {
			return scene;
		}
		if (QMessageBox::question(main, "Añadir una fuente",
					  "Se creará una copia con la fuente que elegiste y se mostrará en la salida. ¿Continuar?",
					  QMessageBox::Yes | QMessageBox::Cancel,
					  QMessageBox::Cancel) != QMessageBox::Yes) {
			return {};
		}
		if (scene.Get() != editedScene().Get() || !nextSceneUuid.isEmpty() ||
		    obs_source_removed(obs_scene_get_source(scene))) {
			info("La escena cambió mientras elegías la fuente.");
			return {};
		}
		return duplicate(scene, str(obs_source_get_name(obs_scene_get_source(scene))) + " · Con fuentes nuevas");
	}
	void saveAs()
	{
		auto scene = editedScene();
		if (!scene) {
			return;
		}
		bool ok = false;
		const QString name =
			QInputDialog::getText(main, "Guardar diseño", "Nombre de la escena:", QLineEdit::Normal,
					      "Copia de " + str(obs_source_get_name(obs_scene_get_source(scene))), &ok)
				.trimmed();
		if (ok && !name.isEmpty()) {
			duplicate(scene, name);
			obs_frontend_save();
			refresh();
		}
	}
	bool add(OBSScene scene, const QString &kind, const QString &name, obs_data_t *settings, bool mediaFile = false)
	{
		if (!scene || obs_source_removed(obs_scene_get_source(scene)) || activeScene(scene)) {
			info("La escena cambió. Vuelve a elegirla antes de añadir la fuente.");
			return false;
		}
		if (kind.isEmpty()) {
			info("El módulo necesario no está disponible en esta instalación.");
			return false;
		}
		const auto before = OBSBasic::BackupScene(scene);
		OBSSourceAutoRelease source = obs_source_create(
			kind.toUtf8().constData(), distinctName(name).toUtf8().constData(), settings, nullptr);
		if (!source) {
			info("No se pudo abrir la fuente.");
			return false;
		}
		// The microphone is chosen separately. Keep camera audio off until explicitly enabled.
		if (qstrcmp(obs_source_get_unversioned_id(source), "dshow_input") == 0)
			obs_source_set_muted(source, true);
		auto item = obs_scene_add(scene, source);
		if (!item) {
			obs_source_remove(source);
			info("No se pudo añadir a la escena.");
			return false;
		}
		const bool visualFile = (obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO) && !isAudioFile(source);
		bool arranged = false;
		if (mediaFile && visualFile) {
			OBSDataAutoRelease data = obs_sceneitem_get_private_settings(item);
			obs_data_set_string(data, "tchurch_role", "content");
			arranged = showMediaBesideCamera(scene, obs_sceneitem_get_id(item));
		}
		if (visualFile && !arranged) {
			place(scene, item, {0, 0, 1, 1});
		}
		saved(scene, before, "Añadir " + name);
		if (scene.Get() == editedScene().Get()) {
			sourcePick->setCurrentIndex(sourcePick->findData(qlonglong(obs_sceneitem_get_id(item))));
		}
		return true;
	}
	bool addCueCamera(const OBSScene &expected, const QString &kind, const Device &selected, obs_data_t *settings)
	{
		const auto groups = cueCameraGroups(expected);
		if (groups.empty()) {
			return false;
		}
		auto stillCurrent = [&] {
			if (expected.Get() != editedScene().Get() || !nextSceneUuid.isEmpty() ||
			    obs_source_removed(obs_scene_get_source(expected))) {
				return false;
			}
			const auto current = cueCameraGroups(expected);
			return current.size() == groups.size() &&
			       std::equal(current.begin(), current.end(), groups.begin(),
					  [](const OBSScene &a, const OBSScene &b) { return a.Get() == b.Get(); });
		};
		if (!stillCurrent()) {
			info("La escena cambió. Vuelve a elegir la cámara.");
			return true;
		}
		const auto parents = cue_camera_detail::parents(expected, groups);
		const bool affectsOutput =
			outputInUse() &&
			(std::any_of(groups.begin(), groups.end(),
				     [](const OBSScene &g) { return obs_source_active(obs_scene_get_source(g)); }) ||
			 std::any_of(parents.begin(), parents.end(),
				     [this](const OBSScene &s) { return activeScene(s); }));
		if (affectsOutput &&
		    QMessageBox::question(
			    main, "Cambiar cámara de Inicio y Cierre",
			    "La salida está activa. Se cambiará la cámara de los grupos de desenfoque de Inicio y Cierre. ¿Continuar?",
			    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
			return true;
		}
		if (!stillCurrent()) {
			info("La escena cambió. Vuelve a elegir la cámara.");
			return true;
		}

		const auto device = selected.value.toString().toUtf8();
		OBSSource camera = reusableCueCamera(expected, device.constData());
		OBSSourceAutoRelease created;
		if (!camera && !kind.isEmpty()) {
			const auto name = distinctName("Cámara · " + selected.label).toUtf8();
			created = obs_source_create(kind.toUtf8().constData(), name.constData(), settings, nullptr);
			camera = created.Get();
			if (camera) obs_source_set_muted(camera, true);
		}
		if (!camera) {
			info("No se pudo abrir la cámara seleccionada.");
			return true;
		}
		auto backup = [&] {
			std::vector<obs_source_t *> related;
			auto include = [&](obs_source_t *source) {
				if (std::find(related.begin(), related.end(), source) == related.end()) {
					related.push_back(source);
				}
			};
			for (const auto &group : groups) {
				for (const auto &item : cue_camera_detail::cameraItems(group)) {
					include(obs_sceneitem_get_source(item));
				}
				include(obs_scene_get_source(group));
			}
			for (const auto &scene : parents) {
				if (scene.Get() != expected.Get()) {
					include(obs_scene_get_source(scene));
				}
			}
			return OBSBasic::BackupScene(expected, &related);
		};
		const auto before = backup();
		if (!replaceCueCamera(expected, groups, camera)) {
			if (created) {
				obs_source_remove(created);
			}
			info("No se pudo reemplazar la cámara en los grupos de desenfoque de Inicio y Cierre.");
			return true;
		}
		for (const auto &group : groups)
			mirrorPersonalScene(group, mirrorDevice.constData());
		main->CreateSceneUndoRedoAction("Cambiar cámara de Inicio y Cierre", before, backup());
		obs_frontend_save();
		refresh();
		return true;
	}
	void addCapture(const OBSScene &expected, Capture type, const Device &selected)
	{
		const bool camera = type == Capture::Camera, mic = type == Capture::Microphone,
			   display = type == Capture::Display;
		const QString title = camera ? "Cámara" : mic ? "Micrófono" : display ? "Pantalla" : "Ventana";
		OBSDataAutoRelease settings = obs_data_create();
		const auto kind = latestType(captureId(type));
		obs_data_set_string(settings, captureKey(type), selected.value.toString().toUtf8().constData());
		if (camera) {
			obs_data_set_bool(settings, "use_custom_audio_device", false);
			obs_data_set_bool(settings, "deactivate_when_not_showing", false);
		}
		if (camera && addCueCamera(expected, kind, selected, settings)) {
			return;
		}
		const auto scene = writable(expected);
		if (scene && add(scene, kind, title + " · " + selected.label, settings, display || type == Capture::Window) &&
		    scene.Get() != expected.Get()) {
			switchScene(obs_scene_get_source(scene));
		}
	}
	void capture(Capture type)
	{
		const auto expected = editedScene();
		if (!expected) {
			return;
		}
		QPointer<Desk> self(this);
		listDevices(type, [self, expected, type](QVector<Device> devices, QString error) {
			if (!self || self->stopped || editedScene().Get() != expected.Get()) {
				return;
			}
			if (!error.isEmpty() || devices.isEmpty()) {
				self->info(error.isEmpty() ? "No hay dispositivos o ventanas disponibles." : error);
				return;
			}
			const QString title = type == Capture::Camera ? "Cámara" : type == Capture::Microphone ? "Micrófono" :
					      type == Capture::Display ? "Pantalla" : "Ventana";
			QDialog dialog(self->main);
			dialog.setWindowTitle("Elegir " + title.toLower());
			auto *form = new QFormLayout(&dialog);
			auto *pick = new QComboBox;
			for (const auto &device : devices) {
				pick->addItem(device.label);
			}
			form->addRow(title, pick);
			auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
			buttons->button(QDialogButtonBox::Ok)->setText("Añadir a la escena");
			buttons->button(QDialogButtonBox::Cancel)->setText("Cancelar");
			form->addRow(buttons);
			QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
			QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
			if (dialog.exec() == QDialog::Accepted) {
				self->addCapture(expected, type, devices[pick->currentIndex()]);
			}
		});
	}
	void file()
	{
		auto expected = editedScene();
		if (!expected) {
			return;
		}
		auto files = QFileDialog::getOpenFileNames(
			main, "Añadir fotos, videos o audio", {},
			"Multimedia (*.png *.jpg *.jpeg *.webp *.gif *.bmp *.tiff *.avif *.mp4 *.mov *.m4v *.mkv *.webm *.avi *.mp3 *.m4a *.wav *.aac *.flac);;Todos los archivos (*)");
		if (files.isEmpty()) {
			return;
		}
		auto scene = writable(expected);
		if (!scene) {
			return;
		}
		bool added = false;
		const QStringList images{"png", "jpg", "jpeg", "webp", "gif", "bmp", "tiff", "avif"};
		for (const auto &path : files) {
			QFileInfo f(path);
			bool image = images.contains(f.suffix().toLower());
			OBSDataAutoRelease settings = obs_data_create();
			obs_data_set_string(settings, image ? "file" : "local_file", path.toUtf8().constData());
			if (!image) {
				obs_data_set_bool(settings, "is_local_file", true);
				obs_data_set_bool(settings, "restart_on_activate", true);
				obs_data_set_bool(settings, "close_when_inactive", true);
				obs_data_set_bool(settings, "clear_on_media_end", false);
			}
			if (add(scene, latestType(image ? "image_source" : "ffmpeg_source"), f.fileName(), settings, true)) {
				added = true;
			}
		}
		if (added && scene.Get() != expected.Get()) {
			switchScene(obs_scene_get_source(scene));
		}
	}
	void applyBackground(const OBSScene &expected, const QString &kind, const QString &name, obs_data_t *settings)
	{
		if (!expected) {
			return;
		}
		const auto scene = writable(expected);
		if (!scene) {
			return;
		}
		const auto before = OBSBasic::BackupScene(scene);
		const bool clearing = !settings;
		const bool changed = clearing ? tchurch::removeBackground(scene) :
				replaceBackground(scene, kind.toUtf8().constData(), distinctName(name).toUtf8().constData(), settings);
		if (!changed) {
			info("No se pudo cambiar el fondo de esta escena.");
			return;
		}
		saved(scene, before, clearing ? "Quitar fondo" : "Cambiar fondo");
		if (scene.Get() != expected.Get()) {
			switchScene(obs_scene_get_source(scene));
		}
	}
	void changeBackground()
	{
		const auto expected = editedScene();
		if (!expected) {
			return;
		}
		QMenu menu(main);
		auto *fileAction = menu.addAction("Imagen o video…");
		auto *colorAction = menu.addAction("Color sólido…");
		const auto selected = menu.exec(backgroundButton->mapToGlobal(QPoint(0, backgroundButton->height())));
		if (!selected) {
			return;
		}

		QString kind, name;
		OBSDataAutoRelease settings = obs_data_create();
		if (selected == fileAction) {
			const auto path = QFileDialog::getOpenFileName(
				main, "Elegir fondo de escena", {},
				"Fondos (*.png *.jpg *.jpeg *.webp *.gif *.bmp *.tiff *.avif *.mp4 *.mov *.m4v *.mkv *.webm *.avi)");
			if (path.isEmpty()) {
				return;
			}
			const QFileInfo file(path);
			const bool image = QImageReader(path).canRead();
			static const QStringList videoExtensions{"mp4", "mov", "m4v", "mkv", "webm", "avi"};
			if (!file.isReadable() || (!image && !videoExtensions.contains(file.suffix().toLower()))) {
				info("Selecciona una imagen o un video que se pueda abrir.");
				return;
			}
			name = "Fondo · " + file.fileName();
			kind = latestType(image ? "image_source" : "ffmpeg_source");
			obs_data_set_string(settings, image ? "file" : "local_file", path.toUtf8().constData());
			if (!image) {
				obs_data_set_bool(settings, "is_local_file", true);
				obs_data_set_bool(settings, "looping", true);
				obs_data_set_bool(settings, "restart_on_activate", true);
				obs_data_set_bool(settings, "close_when_inactive", true);
				obs_data_set_bool(settings, "clear_on_media_end", false);
			}
		} else if (selected == colorAction) {
			const auto color = QColorDialog::getColor(QColor("#23324b"), main, "Color del fondo");
			if (!color.isValid()) {
				return;
			}
			kind = latestType("color_source");
			name = "Fondo · " + color.name().toUpper();
			obs_data_set_int(settings, "color", 0xff000000u | (color.blue() << 16) | (color.green() << 8) | color.red());
		}

		applyBackground(expected, kind, name, settings);
	}
	void sourceAction(const QString &action, int64_t id, const QString &sceneUuid = {},
			  const QString &sourceUuid = {})
	{
		auto scene = editedScene();
		auto *item = scene ? obs_scene_find_sceneitem_by_id(scene, id) : nullptr;
		if (!item) {
			return;
		}
		auto *s = obs_sceneitem_get_source(item);
		if ((!sceneUuid.isEmpty() && sceneUuid != str(obs_source_get_uuid(obs_scene_get_source(scene)))) ||
		    (!sourceUuid.isEmpty() && sourceUuid != str(obs_source_get_uuid(s)))) {
			refresh();
			return;
		}
		if (action == "media-toggle" || action == "media-restart") {
			if (!(obs_source_get_output_flags(s) & OBS_SOURCE_CONTROLLABLE_MEDIA)) {
				return;
			}
			const auto playback = obs_source_media_get_state(s);
			if (action == "media-restart" ||
			    (playback != OBS_MEDIA_STATE_PLAYING && playback != OBS_MEDIA_STATE_PAUSED)) {
				obs_source_media_restart(s);
			} else {
				obs_source_media_play_pause(s, playback == OBS_MEDIA_STATE_PLAYING);
			}
			return;
		}
		if (action == "mute") {
			obs_source_set_muted(s, !obs_source_muted(s));
			obs_frontend_save();
			refresh();
			return;
		}
		if (action == "remove") {
			if (isBackground(item)) {
				return;
			}
			const auto name = str(obs_source_get_name(s));
			const bool wasSelected = sourcePick->currentData() == QVariant::fromValue(qlonglong(id));
			const auto before = OBSBasic::BackupScene(scene);
			obs_sceneitem_remove(item);
			saved(scene, before, "Quitar " + name);
			if (wasSelected) {
				sourcePick->setCurrentIndex(-1);
				refresh();
			}
			return;
		}
		if (action == "properties") {
			obs_frontend_open_source_properties(s);
			return;
		}
		if (action == "transform") {
			obs_scene_enum_items(
				scene,
				[](obs_scene_t *, obs_sceneitem_t *i, void *p) {
					obs_sceneitem_select(i, i == p);
					return true;
				},
				item);
			invoke("actionEditTransform");
			return;
		}
		if (action == "solo" || action == "camera-media") {
			OBSDataAutoRelease meta = obs_source_get_private_settings(s);
			if (*obs_data_get_string(meta, "tchurch_lobby_guest_id") && !obs_sceneitem_visible(item) &&
			    !guestSignalReady(s, false))
				return;
			const bool twoCameras = action == "camera-media" && visiblePeople(sceneItems(scene)) == 2;
			const auto mode = action == "solo"   ? Layout::Solo
					  : twoCameras      ? Layout::CamerasMedia
							    : Layout::CameraMedia;
			arrange(mode, id);
			return;
		}
		if (action == "visible") {
			OBSDataAutoRelease meta = obs_source_get_private_settings(s);
			const char *guestMode = obs_data_get_string(meta, "tchurch_guest_mode");
			const bool roomGuest = *obs_data_get_string(meta, "tchurch_lobby_guest_id");
			const bool wasVisible = obs_sceneitem_visible(item);
			if (roomGuest && !wasVisible && !guestSignalReady(s, qstrcmp(guestMode, "audio") == 0))
				return;
			auto before = OBSBasic::BackupScene(scene);
			if (roomGuest) {
				if (tchurch_broadcast_set_guest_visible(scene, s, guestMode, !wasVisible))
					saved(scene, before, "Cambiar visibilidad");
				return;
			}
			OBSDataAutoRelease state = obs_sceneitem_get_private_settings(item);
			obs_data_set_bool(state, "tchurch_layout_hidden", false);
			if (!wasVisible)
				applyPersonalItemOrientation(item, mirrorDevice.constData());
			obs_sceneitem_set_visible(item, !wasVisible);
			if (!wasVisible) {
				showMediaBesideCamera(scene, id);
			}
			saved(scene, before, "Cambiar visibilidad");
		}
	}
	void buildPersonalTools(QVBoxLayout *sidebar);
	void updatePersonalControls(const PersonalMusic::Status &music);
	void personalAudioAction(int key);
	void showPersonalNote(const QString &message);
	void updateVirtualCameraButton()
	{
		const bool active = obs_frontend_virtualcam_active();
		const bool available = main->VCamEnabled() || active;
		const QString label = active ? QStringLiteral("Detener cámara virtual") : QStringLiteral("Iniciar cámara virtual");
		const QString help = !available ? QStringLiteral("La salida de cámara virtual no está disponible en esta instalación.")
				     : active ? QStringLiteral("La cámara virtual está activa en este equipo.")
					      : QStringLiteral("Comparte el video del estudio como cámara en otras aplicaciones de este equipo.");
		virtualCamera->setEnabled(available);
		virtualCamera->setText(label);
		virtualCamera->setAccessibleName(label);
		virtualCamera->setAccessibleDescription(help);
		virtualCamera->setToolTip(help);
	}
	bool eventFilter(QObject *target, QEvent *event) override;
	void arrange(Layout mode, int64_t focus = -1, OBSData orderUndo = {}, OBSScene fromCue = {});
	void arrangePair(const OBSScene &fromCue);
	void swapCameras();
	void separateNested(int64_t id, bool arrangeAfter, OBSScene fromCue = {});
	void reprioritize(const QString &sceneUuid, const QVector<Item> &expected, int from, int slot);
	void refresh();
	void setFraming(bool enabled);
	void showGuided(bool enable, bool initial = false);
	void build();
	void clearCards(bool flush = false)
	{
		sourceStrip->cancelDrag();
		if (thumbnailPump) {
			thumbnailPump->reset(flush);
		}
		tileViews.clear();
		while (auto *child = cards->takeAt(0)) {
			delete child->widget();
			delete child;
		}
	}
	static void frontendEvent(obs_frontend_event event, void *ptr)
	{
		auto *self = static_cast<Desk *>(ptr);
		if (event == OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED && self->guided) {
			QTimer::singleShot(0, self, [self] {
				if (self->guided && !self->stopped) {
					obs_frontend_set_preview_program_mode(false);
					self->refresh();
				}
			});
		}
		if (event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING ||
		    event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP || event == OBS_FRONTEND_EVENT_EXIT) {
			self->changingCollection = true;
			self->lastNormalProgram.clear();
			mirrorDevice.clear();
			self->mirrorSweep.invalidate();
			self->checkedContentScene.clear();
			self->sceneTimer->stop();
			self->nextSceneUuid.clear();
			PersonalVoice::stop();
			if (event == OBS_FRONTEND_EVENT_EXIT)
				PersonalMusic::shutdown();
		}
		if (event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED)
			self->changingCollection = false;
		// OBS updates the current guided scene before the fade ends. A new take can
		// replace that fade, so listen to scene selection there as well.
		if (event == OBS_FRONTEND_EVENT_SCENE_CHANGED || event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED ||
		    (event == OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED && !obs_frontend_preview_program_mode_active()))
			self->observeProgram();
		if (event == OBS_FRONTEND_EVENT_SCENE_LIST_CHANGED)
			self->mirrorSweep.invalidate();
		if (event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP || event == OBS_FRONTEND_EVENT_EXIT) {
			self->clearCards(true);
			self->quickMixer->clear();
			self->signature.clear();
			if (event == OBS_FRONTEND_EVENT_EXIT) {
				self->stopped = true;
				self->timer->stop();
			}
		}
	}

public:
	explicit Desk(OBSBasic *window)
		: QObject(window), main(window), preview(window->findChild<OBSBasicPreview *>("preview"))
	{
		sceneTimer = new QTimer(this);
		sceneTimer->setSingleShot(true);
		sceneTimer->setInterval(35);
		connect(sceneTimer, &QTimer::timeout, this, [this] { applySceneSwitch(); });
		main->setProperty("tchurchGuidedDesk", QVariant::fromValue(static_cast<QObject *>(this)));
		build();
		qApp->installEventFilter(this);
		timer = new QTimer(this);
		timer->setInterval(550);
		connect(timer, &QTimer::timeout, this, [this] { refresh(); });
		obs_frontend_add_event_callback(frontendEvent, this);
		observeProgram();
		const auto cfg = obs_frontend_get_user_config();
		config_set_default_bool(cfg, configSection, "Guided", true);
		showGuided(config_get_bool(cfg, configSection, "Guided"), true);
		timer->start();
	}
	void showPrepared(const QString &uuid)
	{
		OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.toUtf8().constData());
		switchScene(source);
	}
	~Desk() override
	{
		if (!stopped) {
			obs_frontend_remove_event_callback(frontendEvent, this);
		}
	}
};

void Desk::reprioritize(const QString &sceneUuid, const QVector<Item> &expected, int from, int slot)
{
	auto scene = editedScene();
	if (!guided || stopped || !scene || str(obs_source_get_uuid(obs_scene_get_source(scene))) != sceneUuid) {
		return;
	}
	const auto entries = sceneItems(scene);
	auto order = priorityOrder(entries);
	order.erase(std::remove_if(order.begin(), order.end(), [&](int i) { return !traySource(entries[i]); }),
		    order.end());
	if (from < 0 || from >= int(order.size()) || slot < 0 || slot > int(order.size()) || slot == from ||
	    slot == from + 1 ||
	    !std::equal(order.begin(), order.end(), expected.cbegin(), expected.cend(), [&](int i, const Item &item) {
		    return entries[i].id == item.id && entries[i].uuid == item.uuid;
	    })) {
		return;
	}
	const auto index = order[from];
	const auto &moved = entries[index];
	const auto oldCameras = cameraOrder(entries, order);
	order.erase(order.begin() + from);
	order.insert(order.begin() + (slot > from ? slot - 1 : slot), index);
	const auto before = OBSBasic::BackupScene(scene);
	giveOrder(scene, entries, order);
	OBSDataAutoRelease meta = obs_source_get_private_settings(obs_scene_get_source(scene));
	const auto mode = obs_data_get_int(meta, "tchurch_layout_mode");
	if (mode == int(Layout::CamerasMedia) && oldCameras.size() == 2) {
		const auto newCameras = cameraOrder(entries, order);
		if (oldCameras != newCameras) {
			swapCameraPositions(scene, entries[oldCameras[0]].id, entries[oldCameras[1]].id);
		}
		saved(scene, before, "Reordenar fuentes");
	} else if (canArrange(moved) && (moved.visible || moved.layoutHidden) &&
	    obs_data_has_user_value(meta, "tchurch_layout_mode") && mode >= 0 && mode < int(std::size(choices))) {
		arrange(Layout(mode), -1, before);
	} else {
		saved(scene, before, "Reordenar fuentes");
	}
	for (const auto &tile : tileViews) {
		if (tile.id == moved.id) {
			trayScroll->ensureWidgetVisible(tile.card, 8, 0);
			if (auto *grip = tile.card->findChild<QPushButton *>("tcTileGrip")) {
				grip->setFocus(Qt::OtherFocusReason);
			}
			break;
		}
	}
}

void Desk::arrange(Layout mode, int64_t focus, OBSData orderUndo, OBSScene fromCue)
{
	auto base = fromCue ? fromCue : editedScene();
	if (!base) {
		return;
	}
	auto *baseSource = obs_scene_get_source(base);
	OBSDataAutoRelease meta = obs_source_get_private_settings(baseSource);
	const auto original = QString::fromUtf8(obs_data_get_string(meta, "tchurch_base_scene"));
	OBSSourceAutoRelease program = obs_frontend_get_current_scene();
	const auto entries = sceneItems(base);
	const bool explicitlySelected = focus >= 0;
	const bool hasPriority = std::any_of(entries.cbegin(), entries.cend(),
					     [](const Item &item) { return canArrange(item) && item.priority > 0; });
	if (!fromCue && !explicitlySelected && !hasPriority && mode != Layout::CamerasMedia) {
		focus = sourcePick->currentData().toLongLong();
	}
	std::vector<int> people, content, priority;
	int lead = -1;
	for (const int i : priorityOrder(entries)) {
		const auto &e = entries[i];
		const bool requested = explicitlySelected && e.id == focus &&
				       (mode == Layout::Solo || mode == Layout::CameraMedia || mode == Layout::CamerasMedia);
		if (!canArrange(e) ||
		    (!e.visible && !e.layoutHidden && !requested)) {
			continue;
		}
		if (e.id == focus) {
			lead = i;
		}
		if (mode == Layout::Content && !isPerson(e) && !presentation(e))
			continue;
		(isPerson(e) ? people : content).push_back(i);
		if (hasPriority) {
			priority.push_back(i);
		}
	}
	if (mode == Layout::Content)
		lead = bestContent(base, entries, explicitlySelected ? focus : -1, true);
	const auto positions = plan(mode, people, content, lead, priority);
	const bool paired = mode == Layout::CameraMedia && !people.empty() && !content.empty();
	if (positions.empty()) {
		if (orderUndo) {
			saved(base, orderUndo, "Reordenar fuentes");
		} else {
			info(mode == Layout::Content ? "Muestra un archivo o comparte una pantalla para usar Solo contenido."
						     : "Añade una cámara, una pantalla o un archivo visible para preparar este diseño.");
		}
		return;
	}
	OBSScene target = base;
	const bool direct = guided && mode == Layout::CamerasMedia && !obs_frontend_preview_program_mode_active();
	if (!orderUndo && !direct && (fromCue || original.isEmpty() || baseSource == program.Get() || obs_source_active(baseSource))) {
		const auto label = QString::fromUtf8(choices[int(mode)].label);
		OBSSourceAutoRelease namedBase =
			original.isEmpty() ? nullptr : obs_get_source_by_uuid(original.toUtf8().constData());
		target = duplicate(base,
				   QStringLiteral("%1 · %2").arg(
					   label, str(obs_source_get_name(namedBase ? namedBase.Get() : baseSource))));
		if (!target) {
			return;
		}
		OBSDataAutoRelease p = obs_source_get_private_settings(obs_scene_get_source(target));
		auto baseId = original.isEmpty() ? str(obs_source_get_uuid(baseSource)) : original;
		obs_data_set_string(p, "tchurch_base_scene", baseId.toUtf8().constData());
	}
	const auto cloned = sceneItems(target);
	if (cloned.size() != entries.size()) {
		info("Las fuentes cambiaron. Vuelve a preparar el diseño.");
		return;
	}
	const auto before = orderUndo ? orderUndo : OBSBasic::BackupScene(target);
	for (int i = 0; i < cloned.size(); ++i) {
		if (cloned[i].name != entries[i].name) {
			info("El orden de las fuentes cambió. Vuelve a preparar el diseño.");
			return;
		}
	}
	content.insert(content.end(), people.begin(), people.end());
	auto apply = [&] {
		if (mode == Layout::CamerasMedia || mode == Layout::Content) {
			applyCameraLayout(target, mode, cloned, content, positions);
			return;
		}
		for (int i : content) {
			auto *item = obs_scene_find_sceneitem_by_id(target, cloned[i].id);
			const bool on =
				std::any_of(positions.begin(), positions.end(), [i](auto &slot) { return slot.index == i; });
			OBSDataAutoRelease p = obs_sceneitem_get_private_settings(item);
			obs_data_set_bool(p, "tchurch_layout_hidden", !on);
			obs_sceneitem_set_visible(item, on);
		}
		if (paired) {
			auto *camera = obs_scene_find_sceneitem_by_id(target, cloned[positions[0].index].id);
			auto *media = obs_scene_find_sceneitem_by_id(target, cloned[positions[1].index].id);
			setMediaSlot(target, camera, positions[0].box, true, bool(orderUndo));
			setMediaSlot(target, media, positions[1].box, false, bool(orderUndo));
			stackMedia(camera, media);
		} else {
			for (const auto &slot : positions) {
				auto *item = obs_scene_find_sceneitem_by_id(target, cloned[slot.index].id);
				place(target, item, slot.box);
			}
		}
		if (mode == Layout::Inset && positions.size() == 2) {
			auto *camera = obs_scene_find_sceneitem_by_id(target, cloned[positions[1].index].id);
			auto *background = obs_scene_find_sceneitem_by_id(target, cloned[positions[0].index].id);
			if (obs_sceneitem_get_order_position(camera) < obs_sceneitem_get_order_position(background)) {
				obs_sceneitem_set_order_position(camera, obs_sceneitem_get_order_position(background));
			}
		}
	};
	obs_scene_atomic_update(target, [](void *p, obs_scene_t *) { (*static_cast<decltype(apply) *>(p))(); }, &apply);
	OBSDataAutoRelease p = obs_source_get_private_settings(obs_scene_get_source(target));
	obs_data_unset_user_value(p, guestBaseLayout);
	obs_data_set_int(p, "tchurch_layout_mode", int(mode));
	saved(target, before, orderUndo ? "Reordenar fuentes" : "Aplicar diseño");
	if (!orderUndo) {
		switchScene(obs_scene_get_source(target));
	}
}
void Desk::arrangePair(const OBSScene &fromCue)
{
	auto scene = fromCue ? fromCue : editedScene();
	if (!scene) {
		return;
	}
	const auto entries = sceneItems(scene);
	const auto availablePeople = std::count_if(entries.cbegin(), entries.cend(), [](const Item &e) {
		return (e.visible || e.layoutHidden) && canArrange(e) && isPerson(e);
	});
	const bool hasMedia = std::any_of(entries.cbegin(), entries.cend(), [](const Item &e) {
		return (e.visible || e.layoutHidden) && canArrange(e) && !isPerson(e) && isMedia(e);
	});
	if (availablePeople < 2 || !hasMedia) {
		for (const auto &entry : entries) {
			auto *item = obs_scene_find_sceneitem_by_id(scene, entry.id);
			auto *source = obs_sceneitem_get_source(item);
			if (!entry.visible || !obs_scene_from_source(source) || obs_sceneitem_is_group(item)) {
				continue;
			}
			OBSDataAutoRelease data = obs_source_get_private_settings(source);
			if (obs_data_has_user_value(data, "tchurch_layout_mode") ||
			    *obs_data_get_string(data, "tchurch_base_scene")) {
				separateNested(entry.id, true, fromCue);
				return;
			}
		}
	}
	arrange(Layout::CamerasMedia, -1, {}, fromCue);
}
void Desk::swapCameras()
{
	auto scene = editedScene();
	if (!scene) {
		return;
	}
	OBSDataAutoRelease data = obs_source_get_private_settings(obs_scene_get_source(scene));
	if (obs_data_get_int(data, "tchurch_layout_mode") != int(Layout::CamerasMedia)) {
		return;
	}
	const auto entries = sceneItems(scene);
	auto order = priorityOrder(entries);
	const auto cameras = cameraOrder(entries, order);
	if (cameras.size() != 2) {
		return;
	}
	const auto before = OBSBasic::BackupScene(scene);
	std::iter_swap(std::find(order.begin(), order.end(), cameras[0]), std::find(order.begin(), order.end(), cameras[1]));
	giveOrder(scene, entries, order);
	swapCameraPositions(scene, entries[cameras[0]].id, entries[cameras[1]].id);
	saved(scene, before, "Intercambiar cámaras");
}
void Desk::separateNested(int64_t id, bool arrangeAfter, OBSScene fromCue)
{
	const auto shown = editedScene();
	auto scene = fromCue ? fromCue : shown;
	auto *item = scene ? obs_scene_find_sceneitem_by_id(scene, id) : nullptr;
	auto *nested = item && !obs_sceneitem_is_group(item) ? obs_scene_from_source(obs_sceneitem_get_source(item)) : nullptr;
	if (!nested) {
		return;
	}
	const OBSSceneItem originalItem(item);
	const OBSScene retainedNested(nested);
	const auto name = str(obs_source_get_name(obs_scene_get_source(nested)));
	if (activeScene(scene) &&
	    QMessageBox::question(main, "Separar fuentes",
				  "Se mostrará una copia con las fuentes separadas en la salida actual. ¿Continuar?",
				  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
		return;
	}
	if (editedScene().Get() != shown.Get() || obs_source_removed(obs_scene_get_source(scene)) ||
	    obs_scene_find_sceneitem_by_id(scene, id) != originalItem.Get() ||
	    !nextSceneUuid.isEmpty()) {
		return;
	}
	struct Leaf {
		OBSSceneItem item;
		bool visible;
	};
	struct Scan {
		std::vector<Leaf> leaves;
		static bool collect(obs_scene_t *, obs_sceneitem_t *node, void *p)
		{
			auto &self = *static_cast<Scan *>(p);
			const bool visible = self.parentVisible && obs_sceneitem_visible(node);
			auto *sub = obs_sceneitem_is_group(node) ? nullptr :
				    obs_scene_from_source(obs_sceneitem_get_source(node));
			if (sub && self.depth < 8) {
				const bool previous = std::exchange(self.parentVisible, visible);
				++self.depth;
				obs_scene_enum_items(sub, collect, p);
				--self.depth;
				self.parentVisible = previous;
			} else {
				self.leaves.push_back({OBSSceneItem(node), visible});
			}
			return true;
		}
		bool parentVisible;
		int depth = 0;
	};
	Scan scan{{}, obs_sceneitem_visible(item)};
	obs_scene_enum_items(retainedNested, Scan::collect, &scan);
	if (scan.leaves.empty()) {
		info("La escena seleccionada no tiene fuentes para separar.");
		return;
	}
	const auto originalEntries = sceneItems(scene);
	const auto nestedIndex = std::find_if(originalEntries.cbegin(), originalEntries.cend(),
					      [id](const Item &entry) { return entry.id == id; }) - originalEntries.cbegin();
	auto target = duplicate(scene, (arrangeAfter ? "Dos cámaras · " : "Fuentes separadas · ") + name);
	if (!target) {
		return;
	}
	const auto entries = sceneItems(target);
	if (nestedIndex >= entries.size() || entries[nestedIndex].uuid != originalEntries[nestedIndex].uuid) {
		obs_source_remove(obs_scene_get_source(target));
		return;
	}
	auto *nestedCopy = obs_scene_find_sceneitem_by_id(target, entries[nestedIndex].id);
	int order = obs_sceneitem_get_order_position(nestedCopy);
	QSet<QString> sources;
	bool hasBackground = false;
	for (const auto &entry : entries) {
		if (entry.id != entries[nestedIndex].id) {
			sources.insert(entry.uuid);
			hasBackground |= entry.background && entry.visible;
		}
	}
	bool failed = false;
	for (auto &leaf : scan.leaves) {
		auto *source = obs_sceneitem_get_source(leaf.item);
		const auto uuid = str(obs_source_get_uuid(source));
		if (sources.contains(uuid)) {
			continue;
		}
		auto *copy = obs_scene_add(target, source);
		if (!copy) {
			failed = true;
			break;
		}
		sources.insert(uuid);
		OBSDataAutoRelease srcData = obs_sceneitem_get_private_settings(leaf.item);
		OBSDataAutoRelease copyData = obs_sceneitem_get_private_settings(copy);
		obs_data_apply(copyData, srcData);
		obs_transform_info frame{};
		obs_sceneitem_crop crop{};
		obs_sceneitem_get_info2(leaf.item, &frame);
		obs_sceneitem_get_crop(leaf.item, &crop);
		obs_sceneitem_set_info2(copy, &frame);
		obs_sceneitem_set_crop(copy, &crop);
		applyPersonalItemOrientation(copy, mirrorDevice.constData());
		obs_sceneitem_set_scale_filter(copy, obs_sceneitem_get_scale_filter(leaf.item));
		obs_sceneitem_set_blending_method(copy, obs_sceneitem_get_blending_method(leaf.item));
		obs_sceneitem_set_blending_mode(copy, obs_sceneitem_get_blending_mode(leaf.item));
		obs_sceneitem_set_locked(copy, obs_sceneitem_locked(leaf.item));
		const bool background = obs_data_get_bool(copyData, "tchurch_background");
		obs_sceneitem_set_visible(copy, leaf.visible && (!background || !hasBackground));
		hasBackground |= background && leaf.visible;
		obs_sceneitem_set_order_position(copy, order++);
	}
	if (failed) {
		obs_source_remove(obs_scene_get_source(target));
		info("No se pudieron separar las fuentes. La escena original sigue disponible.");
		return;
	}
	obs_sceneitem_remove(nestedCopy);
	OBSDataAutoRelease data = obs_source_get_private_settings(obs_scene_get_source(target));
	obs_data_unset_user_value(data, "tchurch_layout_mode");
	obs_data_unset_user_value(data, guestBaseLayout);
	if (arrangeAfter) {
		arrangeVisibleParts(target, true, -1);
	}
	switchScene(obs_scene_get_source(target));
	obs_frontend_save();
}
// Personal controls are desk-local. Text entry, other app windows and native OBS controls
// keep their normal shortcuts even while a personal collection is loaded.
static bool acceptsPersonalKeys(QWidget *widget, QWidget *main)
{
	if (!widget || widget->window() != main)
		return false;
	for (auto *part = widget; part && part != main; part = part->parentWidget()) {
		if (part->testAttribute(Qt::WA_InputMethodEnabled) || qobject_cast<QAbstractSpinBox *>(part) ||
		    qobject_cast<QComboBox *>(part) || qobject_cast<QAbstractItemView *>(part) ||
		    part->inherits("QLineEdit") || part->inherits("QTextEdit") ||
		    part->inherits("QPlainTextEdit") || part->inherits("QKeySequenceEdit")) {
			return false;
		}
	}
	return true;
}

bool Desk::eventFilter(QObject *target, QEvent *event)
{
	const auto type = event->type();
	if (type == QEvent::Resize && target == head) {
		const auto width = head->width();
		homeButton->setText(width >= 1010 ? "Tchurch Studio" : "");
		previewName->setVisible(width >= 935);
		destinationsAction->setText(width >= 840 ? "Destinos" : "");
	}
	if (type == QEvent::Resize && target == stageTools) {
		const bool compact = stageTools->width() < 910;
		for (int i = 0; i < layoutButtons.size(); ++i) {
			const auto mode = choices[i].mode;
			const bool frequent = mode == Layout::Solo || mode == Layout::Duo || mode == Layout::Grid ||
					      mode == Layout::CameraMedia || mode == Layout::CamerasMedia;
			layoutButtons[i]->setVisible(!compact || (frequent && stageTools->width() >= 635));
		}
	}
	if ((type != QEvent::ShortcutOverride && type != QEvent::KeyPress && type != QEvent::KeyRelease) ||
	    !guided || stopped || QGuiApplication::applicationState() != Qt::ApplicationActive ||
	    QApplication::activeWindow() != main || QApplication::activeModalWidget() ||
	    QApplication::activePopupWidget()) {
		return false;
	}
	auto *key = static_cast<QKeyEvent *>(event);
	const auto mods = key->modifiers() & ~Qt::KeypadModifier;
	const int code = key->key();
	const bool layout = code >= Qt::Key_1 && code <= Qt::Key_8 && mods == Qt::NoModifier;
	const bool voice = code == Qt::Key_Period && mods == Qt::NoModifier;
	const bool plainAudio = (code == Qt::Key_Minus || code == Qt::Key_Equal) &&
				mods == Qt::NoModifier;
	const bool plus = (code == Qt::Key_Plus || (code == Qt::Key_Equal && key->text() == "+")) &&
			  (mods == Qt::NoModifier || mods == Qt::ShiftModifier);
	if (!voice && !layout && !plainAudio && !plus) return false;
	auto *focus = QApplication::focusWidget();
	if (!acceptsPersonalKeys(qobject_cast<QWidget *>(target), main) ||
	    (focus && !acceptsPersonalKeys(focus, main)) || (!voice && !PersonalMusic::status().enabled)) {
		return false;
	}
	key->accept();
	if (type == QEvent::KeyPress && !key->isAutoRepeat()) {
		if (layout) {
			for (int i = 0; i < layoutButtons.size(); ++i) {
				if (choices[i].personalKey == code - Qt::Key_0) {
					layoutButtons.at(i)->click();
					break;
				}
			}
		} else {
			personalAudioAction(code);
		}
	}
	return true;
}

void Desk::showPersonalNote(const QString &message)
{
	personalFeedback->setText(message);
	personalFeedback->setVisible(!message.isEmpty());
}

void Desk::personalAudioAction(int key)
{
	if (!guided || stopped) return;
	const auto state = PersonalMusic::refresh();
	if (key == Qt::Key_Period) {
		const QString feedback = PersonalVoice::toggle();
		updatePersonalControls(state);
		showPersonalNote(feedback);
	} else if (state.enabled) {
		const auto updated = PersonalMusic::adjustVolume(key == Qt::Key_Minus ? -1 : 1);
		updatePersonalControls(updated);
		showPersonalNote(updated.message);
	}
}

void Desk::updatePersonalControls(const PersonalMusic::Status &music)
{
	const bool wasVisible = !musicButton->isHidden();
	musicButton->setVisible(music.enabled);
	if (wasVisible != music.enabled) {
		designPicker->setToolTip(music.enabled ? "Diseño del escenario · Teclas 1–8" : "Diseño del escenario");
		showPersonalNote({});
		for (int i = 0; i < layoutButtons.size(); ++i) {
			if (!choices[i].personalKey)
				continue;
			auto *button = layoutButtons.at(i);
			button->setToolTip(layoutToolTip(choices[i], music.enabled));
			button->setProperty("layoutActive", QVariant()); // refresh the accessible action description
		}
	}
	if (music.enabled) {
		musicButton->setText("Música");
		const QString track = music.titles.value(music.selected);
		const QString playback = track.isEmpty() ? QStringLiteral("Elegir pista") :
			(music.playing ? QStringLiteral("Reproduciendo: %1") : QStringLiteral("En pausa: %1")).arg(track);
		musicButton->setToolTip(playback + QStringLiteral("\n%1 dB · − / + para ajustar").arg(music.volumeDb));
		musicButton->setAccessibleDescription(musicButton->toolTip());
	}
	const auto voiceStatus = PersonalVoice::status();
	const bool active = PersonalVoice::active();
	const bool wasActive = voiceButton->isChecked();
	{
		const QSignalBlocker block(voiceButton);
		voiceButton->setChecked(active);
	}
	voiceButton->setText(active ? (PersonalVoice::receiving() ? "Aplicación · con audio" : "Aplicación · activa")
				    : "Audio de aplicación");
	voiceButton->setAccessibleName(active ? "Detener audio de aplicación" : "Activar audio de aplicación");
	voiceButton->setAccessibleDescription(active ? voiceStatus : QStringLiteral("Pulsa punto para llevar audio de una aplicación a Programa."));
	if (active || wasActive) showPersonalNote(voiceStatus);
}

void Desk::buildPersonalTools(QVBoxLayout *sidebar)
{
	personalTools = new QWidget;
	personalTools->setObjectName("tcPersonalTools");
	auto *tools = new QVBoxLayout(personalTools);
	tools->setContentsMargins(0, 0, 0, 0);
	tools->setSpacing(3);
	musicButton = new QToolButton;
	musicButton->setPopupMode(QToolButton::InstantPopup);
	auto *menu = new QMenu(musicButton);
	musicButton->setMenu(menu);
	connect(menu, &QMenu::aboutToShow, this, [this, menu] {
		menu->clear();
		const auto state = PersonalMusic::refresh();
		if (!guided || !state.enabled) return;
		menu->addAction("Añadir música…", this, [] { tchurch_broadcast_open_service("music"); });
		menu->addSeparator();
		auto *play = menu->addAction(state.playing ? "Pausar música" : "Reproducir música", this, [this] {
			const auto result = PersonalMusic::toggle();
			updatePersonalControls(result);
			showPersonalNote(result.message);
		});
		play->setEnabled(state.available);
		menu->addAction("Bajar música 3 dB    −", this, [this] { personalAudioAction(Qt::Key_Minus); })->setEnabled(state.available);
		menu->addAction("Subir música 3 dB    +", this, [this] { personalAudioAction(Qt::Key_Plus); })->setEnabled(state.available);
		menu->addSeparator();
		if (state.titles.isEmpty()) menu->addAction("Sin pistas configuradas")->setEnabled(false);
		for (int i = 0; i < state.titles.size(); ++i) {
			const QString title = state.titles.at(i);
			auto *choose = menu->addAction(QString(title).replace('&', "&&"), this, [this, i, title] {
				const auto current = PersonalMusic::refresh();
				if (!guided || !current.enabled || current.titles.value(i) != title) return;
				const auto result = PersonalMusic::select(i);
				updatePersonalControls(result);
				showPersonalNote(result.message);
			});
			choose->setCheckable(true);
			choose->setChecked(i == state.selected);
		}
	});
	voiceButton = button("Audio de aplicación", "tcPersonalVoice");
	voiceButton->setToolTip("Activar o detener audio de una aplicación · Tecla punto");
	voiceButton->setCheckable(true);
	connect(voiceButton, &QPushButton::toggled, this, [this] { personalAudioAction(Qt::Key_Period); });
	tools->addWidget(voiceButton);
	personalFeedback = new QLabel;
	personalFeedback->setWordWrap(true);
	personalFeedback->setObjectName("tcTrayHint");
	personalFeedback->setTextFormat(Qt::PlainText);
	personalFeedback->hide();
	tools->addWidget(personalFeedback);
	sidebar->addWidget(personalTools);
}

void Desk::refresh()
{
	if (stopped || changingCollection)
		return;
	const auto personal = PersonalMusic::refresh();
	const auto device = personal.mirrorCameraDevice.toUtf8();
	if (device != mirrorDevice) {
		mirrorDevice = device;
		mirrorSweep.invalidate();
	}
	// OBS properties, remote controls and reconnects can alter offstage sources outside the desk.
	if (!device.isEmpty() && (!mirrorSweep.isValid() || mirrorSweep.elapsed() >= 3000)) {
		mirrorSweep.start();
		obs_frontend_source_list scenes{};
		obs_frontend_get_scenes(&scenes);
		bool changed = false;
		for (size_t i = 0; i < scenes.sources.num; ++i)
			changed |= mirrorPersonalScene(obs_scene_from_source(scenes.sources.array[i]), device.constData());
		obs_frontend_source_list_free(&scenes);
		if (changed)
			obs_frontend_save();
	}
	if (!guided || main->isMinimized() || sourceStrip->dragging())
		return;
	updatePersonalControls(personal);
	updateVirtualCameraButton();
	auto active = editedScene();
	if (!active) {
		return;
	}
	const auto currentID = str(obs_source_get_uuid(obs_scene_get_source(active)));
	bool contentRepaired = false;
	if (contentOnlyScene(active)) {
		if (currentID != checkedContentScene) {
			contentRepaired = fitContentOnly(active);
			checkedContentScene = currentID;
		}
	} else {
		checkedContentScene.clear();
	}
	// Also repair saved scenes and sources added through other OBS controls.
	if (keepServiceOverlaysOnTop(active) || contentRepaired) {
		obs_frontend_save();
	}
	const auto entries = sceneItems(active);
	auto *source = obs_scene_get_source(active);
	const auto id = str(obs_source_get_uuid(source));
	const bool primary = obs_frontend_streaming_active();
	const auto extra = tchurch_broadcast_active_outputs();
	const bool live = primary || extra > 0, rec = obs_frontend_recording_active();
	QString stateText = live  ? QStringLiteral("EN VIVO")
			    : rec ? QStringLiteral("GRABANDO")
				  : QStringLiteral("FUERA DEL AIRE");
	if (extra) {
		const auto destinations = extra + (primary ? 1 : 0);
		stateText += destinations == 1 ? QStringLiteral(" · 1 destino") : QStringLiteral(" · %1 destinos").arg(destinations);
	}
	if (live && rec) {
		stateText += QStringLiteral(" · GRABANDO");
	}
	status->setText(stateText);
	const auto statusKind = live ? "live" : rec ? "recording" : "idle";
	if (status->property("state").toString() != statusKind) {
		status->setProperty("state", statusKind);
		status->style()->unpolish(status);
		status->style()->polish(status);
	}
	record->setText(rec ? "Detener" : "Grabar");
	record->setAccessibleName(rec ? "Detener grabación" : "Grabar ensayo");
	record->setToolTip(record->accessibleName());
	stream->setText(primary ? "Finalizar" : extra ? "Gestionar" : "Transmitir");
	stream->setAccessibleName(primary ? "Detener transmisión" : extra ? "Gestionar emisiones…" : "Transmitir…");
	stream->setToolTip(stream->accessibleName());
	obs_video_info videoInfo{};
	const QString resolution =
		obs_get_video_info(&videoInfo) && videoInfo.fps_den
			? QStringLiteral("%1p · %2 fps").arg(videoInfo.output_height)
				  .arg(qRound(double(videoInfo.fps_num) / videoInfo.fps_den))
			: QString{};
	previewName->setText(resolution);
	scenePick->setToolTip(str(obs_source_get_name(source)));
	updateHostInputs(active);
	auto *chatDock = main->findChild<QDockWidget *>("tcPrivateCommentsDock");
	{
		const QSignalBlocker block(chatAction);
		chatAction->setChecked(chatDock && !chatDock->isHidden());
	}
	updateLayoutControls(source);
	{
		OBSDataAutoRelease data = obs_source_get_private_settings(source);
		swapCamerasButton->setVisible(obs_data_get_int(data, "tchurch_layout_mode") == int(Layout::CamerasMedia) &&
					      visiblePeople(entries) == 2);
	}
	transport->refresh();
	syncQuickMixer(active);
	removeBackgroundButton->setVisible(std::any_of(entries.cbegin(), entries.cend(),
						       [](const Item &item) { return item.background; }));

	struct obs_frontend_source_list scenes = {};
	obs_frontend_get_scenes(&scenes);
	QStringList sceneNames, sceneIds;
	for (size_t i = 0; i < scenes.sources.num; ++i) {
		sceneNames << str(obs_source_get_name(scenes.sources.array[i]));
		sceneIds << str(obs_source_get_uuid(scenes.sources.array[i]));
	}
	obs_frontend_source_list_free(&scenes);
	{
		OBSSourceAutoRelease program = obs_frontend_get_current_scene();
		const auto programId = str(obs_source_get_uuid(program));
		for (size_t i = 0; i < std::size(sceneCues); ++i) {
			auto *button = sceneCueButtons[i];
			const int index = sceneNames.indexOf(str(sceneCues[i].sceneName));
			const QString uuid = sceneIds.value(index);
			button->setProperty("sceneUuid", uuid);
			button->setVisible(!uuid.isEmpty());
			const bool selected = !uuid.isEmpty() && uuid == programId;
			if (button->property("sceneActive").toBool() != selected) {
				button->setProperty("sceneActive", selected);
				button->setAccessibleDescription(selected ? QStringLiteral("Escena en programa")
									  : QStringLiteral("Mostrar en programa"));
				button->style()->unpolish(button);
				button->style()->polish(button);
				button->update();
			}
		}
	}
	bool different = scenePick->count() != sceneNames.size();
	for (int i = 0; !different && i < sceneNames.size(); ++i) {
		different = sceneNames[i] != scenePick->itemText(i) || sceneIds[i] != scenePick->itemData(i).toString();
	}
	{
		QSignalBlocker block(scenePick);
		if (different) {
			scenePick->clear();
			for (int i = 0; i < sceneNames.size(); ++i) {
				scenePick->addItem(sceneNames[i], sceneIds[i]);
			}
		}
		// Keep keyboard navigation through an open list stable during the periodic refresh.
		if (different || !scenePick->view()->isVisible())
			scenePick->setCurrentIndex(sceneIds.indexOf(id));
	}
	QVector<Item> visuals;
	QString state = id;
	for (const auto &entry : entries) {
		state += QChar(31) + QString::number(entry.id) + QChar(30) + entry.uuid + QChar(30) + entry.name +
			 QString::number(entry.audio) + QString::number(entry.video) + QChar(30) +
			 QString::number(entry.priority);
	}
	for (const int index : priorityOrder(entries)) {
		if (traySource(entries[index])) {
			visuals.push_back(entries[index]);
		}
	}
	if (state == signature) {
		updateSourceActions(active);
		for (auto &tile : tileViews) {
			auto it = std::find_if(entries.begin(), entries.end(),
					       [&](const Item &item) { return item.id == tile.id; });
			if (it != entries.end()) {
				tile.sync(*it, sourcePick->currentData().toLongLong() == it->id);
				if (tile.signal) {
					auto *item = obs_scene_find_sceneitem_by_id(active, tile.id);
					tile.updateGuestSignal(item ? obs_sceneitem_get_source(item) : nullptr);
				}
			}
		}
		return;
	}
	const bool sameScene = signature == id || signature.startsWith(id + QChar(31));
	const int scrollPosition = sameScene ? trayScroll->horizontalScrollBar()->value() : 0;
	const auto previousGuests = std::exchange(trayGuests, {});
	QWidget *arrivingGuest = nullptr;
	signature = state;
	auto selected = sourcePick->currentData();
	{
		QSignalBlocker block(sourcePick);
		sourcePick->clear();
		for (auto &entry : entries) {
			sourcePick->addItem(entry.name, qlonglong(entry.id));
		}
		int index = sourcePick->findData(selected);
		if (index >= 0) {
			sourcePick->setCurrentIndex(index);
		}
	}
	updateSourceActions(active);
	clearCards();
	empty->setVisible(visuals.isEmpty());
	constexpr int cardWidth = 166;
	for (int i = 0; i < visuals.size(); ++i) {
		auto e = visuals[i];
		auto *item = obs_scene_find_sceneitem_by_id(active, e.id);
		auto *s = obs_sceneitem_get_source(item);
		auto card = new QWidget(sourceStrip);
		card->setObjectName("tcTile");
		card->setFixedSize(cardWidth, 124);
		card->setProperty("onStage", e.visible);
		card->setProperty("selected", sourcePick->currentData().toLongLong() == e.id);
		auto selectCard = [this, e, id] {
			auto current = editedScene();
			if (!current || str(obs_source_get_uuid(obs_scene_get_source(current))) != id) {
				return;
			}
			const int index = sourcePick->findData(qlonglong(e.id));
			if (index >= 0) {
				sourcePick->setCurrentIndex(index);
				QMetaObject::invokeMethod(sourcePick, "activated", Q_ARG(int, index));
			}
		};
		auto col = new QVBoxLayout(card);
		col->setContentsMargins(3, 3, 3, 4);
		col->setSpacing(0);
		const auto toggle = [this, e, id] {
			QTimer::singleShot(0, this, [this, e, id] { sourceAction("visible", e.id, id, e.uuid); });
		};
		QPushButton *preview;
		if (e.video) {
			auto *thumb = new Thumbnail(s, card, (cardWidth - 6) * 9 / 16, toggle);
			preview = thumb->control();
			col->addWidget(thumb);
			thumbnailPump->add(thumb);
		} else {
			preview = button({}, "tcAudioTile", toggle);
			preview->setIcon(glyph(e.muted ? Glyph::MicOff : Glyph::Sound, QColor("#75689d")));
			preview->setIconSize({36, 36});
			preview->setFixedHeight((cardWidth - 6) * 9 / 16);
			col->addWidget(preview);
		}
		TileView::syncPreview(preview, e);
		const auto removeItem = [this, e, id] {
			QTimer::singleShot(0, this, [this, e, id] { sourceAction("remove", e.id, id, e.uuid); });
		};
		auto stageBadge = new QLabel(preview);
		stageBadge->setObjectName("tcSourceState");
		stageBadge->setAttribute(Qt::WA_TransparentForMouseEvents);
		stageBadge->move(31, 5);
		TileView::syncBadge(stageBadge, e);
		QLabel *signal = nullptr;
		if (e.kind == "tchurch_guest_receiver" && e.video) {
			signal = new QLabel(preview);
			signal->setObjectName("tcGuestSignal");
			signal->setAttribute(Qt::WA_TransparentForMouseEvents);
			signal->move(5, 65);
		}
		auto name = button(e.name, "tcTileName", selectCard);
		constexpr int removeSize = 21;
		name->setText(QFontMetrics(name->font()).elidedText(e.name, Qt::ElideRight, cardWidth - (e.audio ? 84 : 58)));
		name->setAccessibleName("Seleccionar " + e.name);
		name->setToolTip(e.name);
		name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
		name->setFixedHeight(24);
		auto *remove = button({}, "tcTileRemove", removeItem);
		remove->setFixedSize(removeSize, removeSize);
		remove->setIcon(glyph(Glyph::Close, Qt::white));
		remove->setIconSize({14, 14});
		remove->setAccessibleName(QStringLiteral("Quitar %1 de esta escena").arg(e.name));
		remove->setToolTip(QStringLiteral("Quitar %1 de esta escena").arg(e.name));
		remove->setParent(card);
		remove->move(cardWidth - removeSize - 7, 7);
		auto row = new QHBoxLayout;
		row->setContentsMargins(1, 2, 1, 0);
		row->setSpacing(2);
		col->addLayout(row);
		auto visibility = button({}, "tcTileVisible", toggle);
		visibility->setIconSize({15, 15});
		visibility->setFixedSize(22, 24);
		TileView::syncVisibility(visibility, e);
		row->addWidget(visibility);
		row->addWidget(name, 1);
		auto more = new QToolButton;
		more->setObjectName("tcTileMore");
		more->setFixedSize(22, 24);
		more->setIcon(glyph(Glyph::More));
		more->setIconSize({15, 15});
		more->setToolTip("Opciones de " + e.name);
		more->setAccessibleName("Opciones de " + e.name);
		more->setPopupMode(QToolButton::InstantPopup);
		auto menu = new QMenu(more);
		QPushButton *mute = nullptr;
		if (e.audio) {
			mute = button("", "tcTileMic", [this, e, id] { sourceAction("mute", e.id, id, e.uuid); });
			mute->setIcon(glyph(e.muted ? Glyph::MicOff : Glyph::Mic,
					    e.muted ? QColor("#a33951") : QColor("#52586a")));
			mute->setIconSize({15, 15});
			mute->setFixedSize(22, 24);
			mute->setAccessibleName((e.muted ? "Activar audio de " : "Silenciar ") + e.name);
			mute->setToolTip(e.muted ? "Activar audio de " + e.name : "Silenciar " + e.name);
			row->addWidget(mute);
		}
		if (obs_source_get_output_flags(s) & OBS_SOURCE_CONTROLLABLE_MEDIA) {
			menu->addAction("Pausar o continuar", this,
					[this, e, id] { sourceAction("media-toggle", e.id, id, e.uuid); });
			menu->addAction("Reproducir desde el inicio", this,
					[this, e, id] { sourceAction("media-restart", e.id, id, e.uuid); });
			menu->addSeparator();
		}
		if (e.video) {
			menu->addAction("Solo", this, [this, e, id] { sourceAction("solo", e.id, id, e.uuid); });
		}
		if (canArrange(e) && !isPerson(e) && isMedia(e)) {
			menu->addAction("Mostrar junto a cámara", this,
					[this, e, id] { sourceAction("camera-media", e.id, id, e.uuid); });
		}
		if (e.video) {
			menu->addAction("Ajustar encuadre con valores…", this,
					[this, e, id] { sourceAction("transform", e.id, id, e.uuid); });
		}
		if (obs_scene_from_source(s) && !obs_sceneitem_is_group(item)) {
			menu->addAction("Separar fuentes en una copia", this,
				[this, e, id] {
					auto current = editedScene();
					if (current && str(obs_source_get_uuid(obs_scene_get_source(current))) == id) {
						separateNested(e.id, false);
					}
				});
		}
		auto roles = menu->addMenu("Papel en los diseños");
		roles->menuAction()->setVisible(e.video);
		for (auto entry : {std::pair{"Participante", "person"}, std::pair{"Contenido compartido", "content"},
				   std::pair{"Conservar como capa", "keep"}}) {
			roles->addAction(QString::fromUtf8(entry.first), this, [this, e, entry] {
				auto current = editedScene();
				auto *it = current ? obs_scene_find_sceneitem_by_id(current, e.id) : nullptr;
				if (!it || str(obs_source_get_name(obs_sceneitem_get_source(it))) != e.name) {
					return;
				}
				OBSDataAutoRelease data = obs_sceneitem_get_private_settings(it);
				obs_data_set_string(data, "tchurch_role", entry.second);
				obs_frontend_save();
			});
		}
		menu->addAction("Propiedades…", this, [this, e, id] { sourceAction("properties", e.id, id, e.uuid); });
		menu->addAction("Quitar de esta escena", this, removeItem);
		more->setMenu(menu);
		row->addWidget(more);
		const auto moveTo = [this, id, visuals, i](int slot) {
			QTimer::singleShot(0, this, [this, id, visuals, i, slot] { reprioritize(id, visuals, i, slot); });
		};
		auto grip = new SourceGrip(sourceStrip, i, moveTo);
		grip->setObjectName("tcTileGrip");
		grip->setIcon(glyph(Glyph::Grip, Qt::white));
		grip->setIconSize({14, 14});
		grip->setFixedSize(21, 21);
		grip->setCursor(Qt::OpenHandCursor);
		grip->setAccessibleName("Mover " + e.name);
		grip->setAccessibleDescription(QStringLiteral("Posición %1 de %2. Arrastra o pulsa para mover.")
						       .arg(i + 1)
						       .arg(visuals.size()));
		grip->setToolTip("Arrastra para reordenar. Pulsa para ver las opciones.");
		grip->setEnabled(visuals.size() > 1);
		grip->setParent(card);
		grip->move(7, 7);
		auto addMoveActions = [this, i, count = visuals.size(), moveTo](QMenu *actions) {
			actions->addAction("Mover a la izquierda", this, [moveTo, i] { moveTo(i - 1); })
				->setEnabled(i > 0);
			actions->addAction("Mover a la derecha", this, [moveTo, i] { moveTo(i + 2); })
				->setEnabled(i + 1 < count);
			actions->addAction("Dar prioridad", this, [moveTo] { moveTo(0); })->setEnabled(i > 0);
		};
		auto moveMenu = new QMenu(grip);
		addMoveActions(moveMenu);
		if (visuals.size() > 1) {
			menu->addSeparator();
			addMoveActions(menu);
		}
		connect(grip, &QPushButton::clicked, this,
			[grip, moveMenu] { moveMenu->popup(grip->mapToGlobal(QPoint(0, grip->height()))); });
		cards->addWidget(card);
		if (e.roomGuest) {
			trayGuests.insert(e.uuid);
			if (sameScene && !e.visible && !previousGuests.contains(e.uuid))
				arrivingGuest = card;
		}
		tileViews.push_back({e.id, card, stageBadge, signal, visibility, mute, preview, e.visible, e.muted,
				     sourcePick->currentData().toLongLong() == e.id, e.waitingForSignal});
		tileViews.back().updateGuestSignal(s);
	}
	sourceStrip->layout()->activate();
	trayScroll->horizontalScrollBar()->setValue(scrollPosition);
	if (arrivingGuest)
		trayScroll->ensureWidgetVisible(arrivingGuest, 8, 0);
}

void Desk::setFraming(bool enabled)
{
	framing = enabled;
	using Mode = OBSBasicPreview::FramingMode;
	preview->SetFramingMode(!guided ? Mode::Native : framing ? Mode::Editing : Mode::Clean);
	const QString label = framing ? QStringLiteral("Terminar encuadre") : QStringLiteral("Encuadrar");
	const QString hint = framing ? QStringLiteral("Ocultar las guías y volver al escenario")
				     : QStringLiteral("Mostrar las guías para mover o redimensionar fuentes");
	for (auto *control : {stageFraming, sidebarFraming}) {
		const QSignalBlocker block(control);
		control->setChecked(framing);
		control->setAccessibleName(label);
		control->setToolTip(hint);
	}
	stageFraming->setIcon(framing ? glyph(Glyph::Check, Qt::white) : glyph(Glyph::Edit));
	sidebarFraming->setText(framing ? QStringLiteral("Listo") : label);

	if (!framing)
		return;

	const auto items = sceneItems(editedScene());
	const auto editable = [](const Item &item) { return item.visible && item.video && !item.locked && !item.background; };
	const auto selected = sourcePick->currentData().toLongLong();
	auto item = std::find_if(items.cbegin(), items.cend(),
				 [&](const Item &entry) { return entry.id == selected && editable(entry); });
	if (item == items.cend())
		item = std::find_if(items.cbegin(), items.cend(), editable);
	if (item != items.cend()) {
		const int index = sourcePick->findData(qlonglong(item->id));
		if (index >= 0) {
			sourcePick->setCurrentIndex(index);
			QMetaObject::invokeMethod(sourcePick, "activated", Q_ARG(int, index));
		}
	}
}

void Desk::showGuided(bool enable, bool initial)
{
	if (!initial && guided == enable) {
		return;
	}
	if (!enable) {
		PersonalVoice::stop();
	}
	auto cfg = obs_frontend_get_user_config();
	auto *legacyContext = main->findChild<QWidget *>("contextContainer");
	auto *legacyZoom = main->findChild<QWidget *>("previewXContainer");
	if (enable) {
		legacyContextVisible = legacyContext && !legacyContext->isHidden();
		legacyZoomVisible = legacyZoom && !legacyZoom->isHidden();
		if (legacyContext) {
			legacyContext->hide();
		}
		if (legacyZoom) {
			legacyZoom->hide();
		}
	} else if (!initial) {
		if (legacyContext) {
			legacyContext->setVisible(legacyContextVisible);
		}
		if (legacyZoom) {
			legacyZoom->setVisible(legacyZoomVisible);
		}
	}

	if (enable) {
		if (!initial || !config_has_user_value(cfg, configSection, "AdvancedLayout")) {
			dock->hide();
			config_set_string(cfg, configSection, "AdvancedLayout",
					  main->saveState().toBase64().constData());
		}
		for (auto other : main->findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
			if (other != dock) {
				other->hide();
			}
		}
		main->addDockWidget(Qt::LeftDockWidgetArea, dock);
		dock->hide();
	} else {
		dock->hide();
		clearCards();
		signature.clear();
		if (!initial) {
			main->restoreState(
				QByteArray::fromBase64(config_get_string(cfg, configSection, "AdvancedLayout")));
		}
		if (auto *comments = main->findChild<QDockWidget *>("tcPrivateCommentsDock"))
			comments->hide();
	}
	head->setVisible(enable);
	stageTools->setVisible(enable);
	tray->setVisible(enable);
	controlBar->setVisible(enable);
	rail->setVisible(enable);
	guided = enable;
	setFraming(false);
	if (guided) {
		obs_frontend_set_preview_program_mode(false);
		if (!obs_frontend_preview_enabled()) {
			obs_frontend_set_preview_enabled(true);
		}
	} else {
		sceneTimer->stop();
		nextSceneUuid.clear();
		transport->hide();
		showQuickMixer(false);
	}
	config_set_bool(cfg, configSection, "Guided", enable);
	config_save_safe(cfg, "tmp", nullptr);
	if (guided) {
		refresh();
	}
}

void Desk::build()
{
	thumbnailPump = new ThumbnailPump(this);
	main->setStyleSheet(main->styleSheet() + QStringLiteral(R"(
QDockWidget#tcProductionDock{border:0;background:#ffffff;}
QWidget#tcWordmark, QWidget#tcSidebar, QWidget#tcStageHeader, QWidget#tcStageTools{background:#ffffff;color:#222534;}
QScrollArea#tcSideScroll {background:#ffffff;border:0;}
QScrollArea#tcTrayScroll,QWidget#tcSourceStrip{background:#f3f3f7;border:0;}
QWidget#tcBackstage{background:#f3f3f7;color:#222534;border-top:1px solid #dddde5;}
QWidget#tcAudioPanel{background:#f8f7fc;color:#313447;border-top:1px solid #dfdce9;}
QWidget#tcBackstage QPushButton#tcTrayAction,QWidget#tcAudioPanel QPushButton#tcTrayAction{
 background:#fff;color:#3f3a53;border:1px solid #d7d3e5;border-radius:5px;padding:4px 9px;font-size:11px;font-weight:550;
}
QWidget#tcBackstage QPushButton#tcTrayAction:hover,QWidget#tcAudioPanel QPushButton#tcTrayAction:hover{background:#eee9f8;}
QWidget#tcSidebar QPushButton#tcRemoveSource{background:#fff;color:#913f58;border:1px solid #e5d5db;border-radius:5px;padding:4px 9px;font-size:11px;font-weight:550;}
QWidget#tcSidebar QPushButton#tcRemoveSource:hover{background:#fbedf1;}
QWidget#tcSidebar QPushButton#tcRemoveSource:disabled{color:#85818a;background:#f1eff4;border-color:#dfdae4;}
QWidget#tcStageHeader{border-bottom:1px solid #d9dae3;}
QWidget#tcStageTools{border-top:1px solid #e2e3ec;}
QWidget#tcTransport{background:#f8f7fc;color:#313447;border-top:1px solid #dfdce9;}
QLabel#tcTransportName{color:#453e66;font-size:11px;font-weight:650;}
QLabel#tcTransportTime{color:#4d5265;font-size:11px;}
QWidget#tcTransport QPushButton{background:#fff;color:#37324d;border:1px solid #d8d4e6;border-radius:5px;padding:4px 6px;font-size:11px;}
QWidget#tcTransport QPushButton:hover,QWidget#tcTransport QPushButton:focus{background:#ede8fa;border-color:#a995d3;}
QWidget#tcTransport QPushButton:disabled{color:#77758a;background:#f1eff7;}
QWidget#tcTransport QCheckBox{color:#494660;font-size:11px;}
QWidget#tcTransport QSlider::groove:horizontal{height:4px;background:#dbd5e8;border-radius:2px;}
QWidget#tcTransport QSlider::sub-page:horizontal{background:#7160b2;border-radius:2px;}
QWidget#tcTransport QSlider::handle:horizontal{width:12px;background:#5c4aa6;border:1px solid #fff;border-radius:6px;margin:-4px 0;}
QWidget#tcTransport QSlider::handle:horizontal:disabled{background:#a5a1b3;}
QLabel#tcWordmarkText{font-size:17px;font-weight:700;color:#282439;}
QWidget#tcStageHeader QPushButton#tcStudioHome{background:transparent;border:0;padding:0 4px 0 0;font-size:16px;font-weight:700;color:#232338;}
QWidget#tcStageHeader QPushButton#tcToggleTools,QPushButton#tcCloseTools{padding:0;background:transparent;border:0;border-radius:7px;}
QWidget#tcStageHeader QPushButton#tcToggleTools:hover,QWidget#tcStageHeader QPushButton#tcToggleTools:checked,QPushButton#tcCloseTools:hover{background:#edeaf9;}
QWidget#tcStageHeader QPushButton#tcDestinations{background:transparent;border:0;padding:6px 8px;}
QWidget#tcStageHeader QPushButton#tcDestinations:hover{background:#f0eef8;}
QWidget#tcStageHeader QComboBox#tcScene{font-weight:600;font-size:13px;color:#282941;border-radius:7px;background:#f5f6fa;border-color:#e5e6ef;}
QWidget#tcStageHeader QComboBox#tcScene::drop-down{background:transparent;border:0;}
QWidget#tcStageHeader QPushButton#tcRecord{border-radius:8px;font-weight:600;font-size:12px;padding:6px 10px;}
QLabel#tcCaption{font-size:11px;color:#646575;}
QLabel#tcHeading{font-size:13px;font-weight:650;color:#323446;}
QLabel#tcTrayHint{font-size:11px;color:#66637a;}
QPushButton#tcPersonalVoice{background:#fff;color:#34304b;border:1px solid #d6d1e1;border-radius:5px;min-height:28px;}
QPushButton#tcPersonalVoice:checked{background:#543d91;color:white;border-color:#45317b;}
QPushButton#tcPersonalVoice:focus{border:2px solid #8263ba;}
QLabel#tcSection{font-size:11px;font-weight:650;color:#686a7a;}
QLabel#tcStatus{background:#eeeff3;color:#505561;padding:4px 9px;border-radius:9px;font-size:10px;font-weight:650;}
QLabel#tcStatus[state="live"],QLabel#tcStatus[state="recording"]{color:#962940;background:#fbe9ed;}
QWidget#tcSidebar QPushButton,QWidget#tcStageHeader QPushButton,QWidget#tcStageTools QPushButton,
QToolButton#tcSideMore,QToolButton#tcDetails{
 border:1px solid #dcdde5;border-radius:6px;padding:5px 9px;background:#ffffff;color:#343748;font-size:12px;font-weight:550;
}
QWidget#tcSidebar QPushButton:hover,QWidget#tcStageHeader QPushButton:hover,QWidget#tcStageTools QPushButton:hover,
QToolButton#tcSideMore:hover,QToolButton#tcDetails:hover{background:#f0edf8;color:#4b3c90;border-color:#c5bcde;}
QWidget#tcSidebar QPushButton:disabled,QWidget#tcStageTools QPushButton:disabled {color:#848695;background:#f2f2f5;}
QWidget#tcStageHeader QPushButton#tcTransmit{background:#5949bf;color:#ffffff;border:1px solid #5544b9;border-radius:8px;font-weight:650;font-size:13px;padding:6px 16px;}
QWidget#tcStageHeader QPushButton#tcTransmit:hover{background:#493994;}
QWidget#tcSidebar QPushButton#tcSourceLink,QWidget#tcSidebar QPushButton#tcServiceLink,QWidget#tcSidebar QPushButton#tcVirtualCamera,QToolButton#tcSideMore{
 text-align:left;border:0;background:transparent;padding:6px 8px;color:#3d4050;
}
QWidget#tcSidebar QPushButton#tcSourceLink:hover,QWidget#tcSidebar QPushButton#tcServiceLink:hover,QWidget#tcSidebar QPushButton#tcVirtualCamera:hover,QToolButton#tcSideMore:hover{background:#f0edf8;color:#51429b;}
QWidget#tcSidebar QPushButton#tcAdvanced,QToolButton#tcDetails{color:#626576;text-align:left;background:#f7f7f9;border-color:#e0e1e7;}
QComboBox#tcScene,QComboBox#tcSources{color:#282b39;background:#fafafc;border:1px solid #d8d9e2;border-radius:5px;padding:5px 22px 5px 8px;}
QComboBox#tcScene::drop-down,QComboBox#tcSources::drop-down {border:0;border-left:1px solid #d8d9e2;background:#eeedf3;border-top-right-radius:5px;border-bottom-right-radius:5px;width:22px;}
QComboBox#tcScene::down-arrow,QComboBox#tcSources::down-arrow {image:url(theme:Light/down.svg);width:10px;height:10px;}
QFrame#tcRule{background:#e1e2e8;border:0;max-height:1px;}
QToolButton#tcLayout{background:transparent;border:1px solid transparent;border-radius:6px;padding:2px;}
QToolButton#tcLayout:hover{background:#ebe7f7;border-color:#b7acd9;}
QToolButton#tcLayout[layoutActive="true"]{background:#6453c5;border-color:#6453c5;color:#fff;}
QToolButton[sceneCue="true"]{background:#f1edf9;border:1px solid #d9d0eb;border-radius:5px;padding:2px 8px;color:#4b3c87;font-weight:600;}
QToolButton[sceneCue="true"]:hover,QToolButton[sceneCue="true"]:focus{background:#e8e1f6;border-color:#a697cb;}
QToolButton[sceneCue="true"][sceneActive="true"]{background:#6857b6;border-color:#5544a0;color:#fff;}
QWidget#tcStageTools QPushButton#tcCompact,QToolButton#tcSceneAdd{background:#fff;color:#424759;border:1px solid #dadce4;border-radius:5px;padding:3px;}
QWidget#tcStageTools QPushButton#tcStageFraming{padding:3px;}
QWidget#tcStageTools QPushButton#tcStageFraming:checked,QWidget#tcSidebar QPushButton#tcEdit:checked{background:#5745ad;color:#fff;border-color:#493994;}
QWidget#tcStageTools QPushButton#tcStageFraming:focus,QWidget#tcSidebar QPushButton#tcEdit:focus{border:2px solid #8263ba;}
QToolButton#tcSceneAdd::menu-indicator,QToolButton#tcTileMore::menu-indicator,QToolButton#tcSideMore::menu-indicator{image:none;}
QWidget#tcTile{background:#fff;border:1px solid #d5d8e3;border-radius:8px;}
QWidget#tcTile[onStage="true"]{border:1px solid #94c5b8;}
QWidget#tcTile[selected="true"]{border:1px solid #8b79c5;background:#f4f2ff;}
QPushButton#tcAudioTile{background:#eae6f6;border:1px solid transparent;border-radius:3px;}
QPushButton#tcAudioTile[onStage="false"]{background:#e6e3ec;}
QPushButton#tcAudioTile:hover,QPushButton#tcAudioTile:focus{border-color:#a393c4;}
QPushButton#tcThumbnail{border:2px solid transparent;margin:0;padding:0;background:transparent;}
QPushButton#tcThumbnail:focus{border-color:#b6a3ee;}
QLabel#tcSourceState{background:#343141;color:#ffffff;font-size:10px;font-weight:600;padding:2px 6px;border-radius:4px;}
QLabel#tcSourceState[visibleSource="true"]{background:#1b6454;color:#ffffff;}
QLabel#tcGuestSignal{background:rgba(20,22,33,215);color:white;padding:2px 5px;border-radius:4px;font-size:10px;}
QPushButton#tcTileName{background:transparent;color:#272938;text-align:left;border:0;padding:0;font-size:12px;font-weight:600;}
QPushButton#tcTileRemove,QPushButton#tcTileGrip{background:rgba(19,21,34,174);border:0;border-radius:5px;padding:0;}
QPushButton#tcTileRemove:hover,QPushButton#tcTileRemove:focus{background:#ba3248;}
QPushButton#tcTileVisible,QPushButton#tcTileMic,QToolButton#tcTileMore{
 color:#4d5263;background:transparent;border:0;border-radius:4px;padding:2px 3px;font-size:10px;min-height:17px;
}
QPushButton#tcTileVisible:hover,QPushButton#tcTileMic:hover,QToolButton#tcTileMore:hover {background:#eeeaf8;}
QPushButton#tcTileGrip:hover,QPushButton#tcTileGrip:focus{background:#5749b6;}
QPushButton#tcTileGrip:disabled{background:transparent;}
QWidget#tcControlBar{background:white;border-top:1px solid #e0e1e9;}
QWidget#tcControlBar QToolButton{background:transparent;border:1px solid transparent;border-radius:9px;color:#2a2e41;font-size:12px;font-weight:550;padding:2px 3px;}
QWidget#tcControlBar QToolButton:hover,QToolButton#tcRailButton:hover,QToolButton#tcDesignPicker:hover{background:#f0eff8;border-color:#f0eff8;}
QWidget#tcControlBar QToolButton:focus,QToolButton#tcRailButton:focus,QToolButton#tcLayout:focus{border-color:#8675cf;}
QWidget#tcControlBar QToolButton#tcInvite,QWidget#tcControlBar QToolButton:checked,QToolButton#tcRailButton:checked{background:#eeeafd;color:#5140a6;}
QWidget#tcControlBar QToolButton#tcInvite:hover{background:#e2dcfa;}
QWidget#tcControlBar QToolButton[off="true"]{background:#fce9ee;color:#a42b45;}
QToolButton#tcPresent::menu-button{width:15px;border-left:0;}
QToolButton#tcPresent::menu-arrow{image:url(theme:Light/down.svg);width:10px;height:10px;}
QToolButton#tcDesignPicker{background:transparent;border:1px solid transparent;border-radius:6px;padding:2px;color:#353849;}
QToolButton#tcDesignPicker::menu-indicator,QToolButton#tcRailButton::menu-indicator,QToolButton#tcAddTile::menu-indicator{image:none;width:0;}
QToolButton#tcAddTile{border:1px dashed #b4b0d1;background:#f6f5fc;font-weight:600;font-size:12px;color:#6152a4;border-radius:8px;}
QToolButton#tcAddTile:hover{background:#ece8fc;}
QScrollArea#tcRail,QWidget#tcShortcuts{background:#fff;border:0;}
QToolButton#tcRailButton{background:transparent;border:1px solid transparent;border-radius:8px;color:#42465f;font-size:11px;font-weight:550;padding:3px;}
QLabel#tcEmpty{background:#fafafc;border:1px dashed #c6cad5;border-radius:6px;color:#5c6070;padding:10px;font-size:12px;}
)"));

	auto central = qobject_cast<QVBoxLayout *>(main->centralWidget()->layout());
	// Keep the stage itself native. Every piece of chrome belongs to the operator window.
	head = new QWidget;
	head->setObjectName("tcStageHeader");
	auto top = new QHBoxLayout(head);
	top->setContentsMargins(16, 8, 15, 8);
	top->setSpacing(8);
	toolsToggle = button({}, "tcToggleTools");
	toolsToggle->setAccessibleName("Herramientas del estudio");
	toolsToggle->setToolTip("Herramientas del estudio");
	toolsToggle->setCheckable(true);
	toolsToggle->setIcon(glyph(Glyph::Menu));
	toolsToggle->setIconSize({20, 20});
	toolsToggle->setFixedSize(34, 34);
	top->addWidget(toolsToggle);
	homeButton = button("Tchurch Studio", "tcStudioHome", [] { tchurch_open_home(); });
	homeButton->setIcon(QIcon(":/tchurch/Studio.ico"));
	homeButton->setIconSize({29, 29});
	homeButton->setAccessibleName("Inicio");
	homeButton->setToolTip("Volver a Inicio");
	top->addWidget(homeButton);
	top->addSpacing(6);
	scenePick = new QComboBox;
	scenePick->setObjectName("tcScene");
	scenePick->setAccessibleName("Elegir escena");
	scenePick->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	scenePick->setMinimumContentsLength(6);
	scenePick->setMinimumWidth(82);
	scenePick->setMaximumWidth(335);
	scenePick->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	connect(scenePick, &QComboBox::activated, this, [this](int index) { chooseScene(index); });
	top->addWidget(scenePick, 4);
	auto *addMenu = new QToolButton;
	addMenu->setObjectName("tcSceneAdd");
	addMenu->setIcon(glyph(Glyph::Plus));
	addMenu->setIconSize({16, 16});
	addMenu->setFixedSize(30, 30);
	addMenu->setAccessibleName("Crear o copiar escena");
	addMenu->setToolTip("Crear o copiar escena");
	addMenu->setPopupMode(QToolButton::InstantPopup);
	auto *sceneMenu = new QMenu(addMenu);
	sceneMenu->addAction("Nueva escena…", this, [this] { createScene(); });
	sceneMenu->addAction("Guardar diseño como escena…", this, [this] { saveAs(); });
	addMenu->setMenu(sceneMenu);
	top->addWidget(addMenu);
	top->addStretch(1);
	previewName = new QLabel;
	previewName->setObjectName("tcCaption");
	top->addWidget(previewName);
	status = new QLabel;
	status->setFixedHeight(25);
	status->setAlignment(Qt::AlignCenter);
	status->setObjectName("tcStatus");
	top->addWidget(status);
	destinationsAction = button("Destinos", "tcDestinations", [] { tchurch_broadcast_open_service("destinations"); });
	destinationsAction->setAccessibleName("Gestionar destinos de emisión");
	destinationsAction->setToolTip("Gestionar destinos de emisión");
	destinationsAction->setIcon(glyph(Glyph::Sliders));
	destinationsAction->setIconSize({16, 16});
	top->addWidget(destinationsAction);
	record = button("Grabar ensayo", "tcRecord", [this] {
		if (auto b = main->findChild<QPushButton *>("recordButton"); b && b->isEnabled()) {
			b->click();
		}
	});
	record->setIcon(glyph(Glyph::Record, QColor("#b3445d")));
	record->setIconSize({15, 15});
	top->addWidget(record);
	stream = button("Transmitir…", "tcTransmit", [this] {
		if (!obs_frontend_streaming_active() && tchurch_broadcast_active_outputs() > 0) {
			tchurch_broadcast_open_service("destinations");
			return;
		}
		if (!obs_frontend_streaming_active()) {
			auto *auth = main->GetAuth();
			auto *service = main->GetService();
			const bool primaryConfigured = (auth && auth->external()) ||
						       (service && obs_service_can_try_to_connect(service));
			if (tchurch_broadcast_prompt_saved_outputs(primaryConfigured))
				return;
			QString destination = "la salida principal de OBS";
			if (service && str(obs_service_get_id(service)) == "rtmp_common") {
				OBSDataAutoRelease settings = obs_service_get_settings(service);
				const auto name = str(obs_data_get_string(settings, "service")).trimmed();
				if (!name.isEmpty())
					destination = name.left(64);
			}
			QMessageBox prompt(QMessageBox::Question, "Iniciar transmisión",
					   QStringLiteral("¿Transmitir ahora a %1?").arg(destination), QMessageBox::Cancel, main);
			prompt.setTextFormat(Qt::PlainText);
			auto *start = prompt.addButton("Transmitir", QMessageBox::AcceptRole);
			auto *destinations = prompt.addButton("Destinos…", QMessageBox::ActionRole);
			prompt.setDefaultButton(QMessageBox::Cancel);
			prompt.exec();
			if (prompt.clickedButton() == destinations) {
				tchurch_broadcast_open_service("destinations");
				return;
			}
			if (prompt.clickedButton() != start || obs_frontend_streaming_active() || tchurch_broadcast_active_outputs())
				return;
		}
		if (auto *control = main->findChild<QPushButton *>("streamButton"); control && control->isEnabled())
			control->click();
	});
	stream->setIcon(glyph(Glyph::Air, Qt::white));
	stream->setIconSize({16, 16});
	top->addWidget(stream);
	central->insertWidget(0, head);

	transport = new Transport([this] { return currentPlayback(); });
	central->addWidget(transport);
	stageTools = new QWidget;
	stageTools->setObjectName("tcStageTools");
	stageTools->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	auto bar = new QHBoxLayout(stageTools);
	bar->setContentsMargins(14, 6, 14, 6);
	bar->setSpacing(4);
	designPicker = new QToolButton;
	designPicker->setObjectName("tcDesignPicker");
	designPicker->setAccessibleName("Diseño del escenario");
	designPicker->setIcon(glyph(Glyph::More));
	designPicker->setIconSize({18, 18});
	designPicker->setToolTip("Diseño del escenario");
	designPicker->setCursor(Qt::PointingHandCursor);
	designPicker->setPopupMode(QToolButton::InstantPopup);
	designPicker->setFixedSize(34, 30);
	auto *designMenu = new QMenu(designPicker);
	designPicker->setMenu(designMenu);
	for (size_t i = 0; i < std::size(sceneCues); ++i) {
		const auto &cue = sceneCues[i];
		auto *button = new QToolButton;
		sceneCueButtons[i] = button;
		button->setObjectName(str(cue.objectName));
		button->setProperty("sceneCue", true);
		button->setText(str(cue.label));
		button->setToolButtonStyle(Qt::ToolButtonTextOnly);
		button->setAccessibleName(str(cue.label));
		button->setAccessibleDescription(QStringLiteral("Mostrar en programa"));
		button->setToolTip(str(cue.sceneName));
		button->setCursor(Qt::PointingHandCursor);
		button->setFixedHeight(29);
		button->hide();
		bar->addWidget(button);
		connect(button, &QToolButton::clicked, this, [this, button] {
			const auto uuid = button->property("sceneUuid").toString();
			OBSSourceAutoRelease scene = obs_get_source_by_uuid(uuid.toUtf8().constData());
			switchScene(scene);
		});
	}
	bar->addStretch(1);
	for (const auto &choice : choices) {
		auto *action = designMenu->addAction(layoutIcon(choice.mode), QString::fromUtf8(choice.label), this,
						     [this, mode = choice.mode] { applyDesign(mode); });
		action->setCheckable(true);
		auto b = new QToolButton;
		b->setObjectName("tcLayout");
		b->setAccessibleName(QString::fromUtf8(choice.label));
		b->setToolTip(layoutToolTip(choice, false));
		b->setCursor(Qt::PointingHandCursor);
		b->setIcon(layoutIcon(choice.mode));
		b->setIconSize({29, 19});
		b->setFixedSize(38, 30);
		layoutButtons.push_back(b);
		connect(b, &QToolButton::clicked, this, [this, mode = choice.mode] { applyDesign(mode); });
		bar->addWidget(b);
	}
	bar->addWidget(designPicker);
	bar->addStretch(1);
	auto compact = [&](const QString &name, Glyph icon, std::function<void()> action) {
		auto b = button({}, "tcCompact", action);
		b->setAccessibleName(name);
		b->setToolTip(name);
		b->setIcon(glyph(icon));
		b->setIconSize({16, 16});
		b->setFixedSize(29, 29);
		bar->addWidget(b);
		return b;
	};
	stageFraming = compact("Encuadrar", Glyph::Edit, {});
	stageFraming->setObjectName("tcStageFraming");
	stageFraming->setCheckable(true);
	connect(stageFraming, &QPushButton::toggled, this, &Desk::setFraming);
	backgroundButton = button("Fondo", "tcCompact", [this] { changeBackground(); });
	backgroundButton->setAccessibleName("Fondo de escena");
	backgroundButton->setToolTip("Cambiar el fondo de esta escena");
	bar->addWidget(backgroundButton);
	removeBackgroundButton = button("×", "tcCompact", [this] { applyBackground(editedScene(), {}, {}, nullptr); });
	removeBackgroundButton->setAccessibleName("Quitar fondo");
	removeBackgroundButton->setToolTip("Quitar el fondo de esta escena");
	removeBackgroundButton->setFixedWidth(26);
	removeBackgroundButton->hide();
	bar->addWidget(removeBackgroundButton);
	auto full = compact("Ampliar", Glyph::Expand, [this] {
		const int display = QGuiApplication::screens().indexOf(main->screen());
		obs_frontend_open_projector("StudioProgram", std::max(display, 0), nullptr, nullptr);
	});
	full->setToolTip("Programa a pantalla completa · Esc para cerrar");
	central->addWidget(stageTools);
	audioPanel = new QWidget;
	audioPanel->setObjectName("tcAudioPanel");
	audioPanel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	auto *audioLayout = new QVBoxLayout(audioPanel);
	audioLayout->setContentsMargins(14, 5, 14, 6);
	audioLayout->setSpacing(3);
	auto *audioHeader = new QHBoxLayout;
	auto *audioTitle = new QLabel("Mezclador de audio");
	audioTitle->setObjectName("tcHeading");
	audioHeader->addWidget(audioTitle);
	audioHeader->addStretch();
	audioHeader->addWidget(button("Avanzado", "tcTrayAction", [this] { showNativeMixer(); }));
	auto *closeMixer = button("Cerrar", "tcTrayAction", [this] { showQuickMixer(false); });
	closeMixer->setAccessibleName("Cerrar mezclador");
	audioHeader->addWidget(closeMixer);
	audioLayout->addLayout(audioHeader);
	quickMixer = new QuickMixer(audioPanel);
	audioLayout->addWidget(quickMixer);
	quickMixer->show();
	audioPanel->hide();
	central->addWidget(audioPanel);

	tray = new QWidget;
	tray->setObjectName("tcBackstage");
	tray->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	auto trayCol = new QVBoxLayout(tray);
	trayCol->setContentsMargins(16, 9, 16, 7);
	trayCol->setSpacing(5);
	controlBar = new QWidget;
	controlBar->setObjectName("tcControlBar");
	controlBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	auto *actions = new QHBoxLayout(controlBar);
	actions->setContentsMargins(10, 8, 10, 9);
	actions->setSpacing(7);
	actions->addStretch();
	auto control = [this, actions](const char *id, const QString &title, Glyph icon, std::function<void()> trigger) {
		auto *tool = new QToolButton;
		tool->setObjectName(id);
		tool->setText(title);
		tool->setToolTip(title);
		tool->setAccessibleName(title);
		tool->setIcon(glyph(icon, QColor("#303549")));
		tool->setIconSize({23, 23});
		tool->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
		tool->setCursor(Qt::PointingHandCursor);
		tool->setFixedSize(88, 56);
		if (trigger)
			connect(tool, &QToolButton::clicked, this, std::move(trigger));
		actions->addWidget(tool);
		return tool;
	};
	hostMic = control("tcHostMic", "Micrófono", Glyph::Mic, [this] { toggleHostInput(false); });
	hostCamera = control("tcHostCamera", "Cámara", Glyph::Camera, [this] { toggleHostInput(true); });
	auto *present = control("tcPresent", "Compartir", Glyph::Present, [this] { capture(Capture::Display); });
	present->setAccessibleName("Compartir pantalla o elegir otra fuente");
	present->setToolTip("Compartir pantalla. Abre el menú para elegir una ventana o un archivo.");
	present->setPopupMode(QToolButton::MenuButtonPopup);
	present->setFixedWidth(105);
	auto *pop = new QMenu(present);
	pop->addAction("Compartir pantalla…", this, [this] { capture(Capture::Display); });
	pop->addAction("Compartir ventana…", this, [this] { capture(Capture::Window); });
	pop->addAction("Foto, video o audio…", this, [this] { file(); });
	present->setMenu(pop);
	auto *invite = control("tcInvite", "Invitar", Glyph::People, [] { tchurch_broadcast_open_service("guests"); });
	invite->setAccessibleName("Invitar participantes");
	invite->setToolTip("Invitar participantes");
	invite->setIcon(glyph(Glyph::People, QColor("#5043b2")));
	mixerAction = control("tcMixer", "Audio", Glyph::Sound, {});
	connect(mixerAction, &QToolButton::toggled, this, [this](bool visible) { showQuickMixer(visible); });
	mixerAction->setCheckable(true);
	mixerAction->setAccessibleName("Mezclador de audio");
	auto *settings = control("tcSettings", "Ajustes", Glyph::Sliders, [this] { invoke("action_Settings"); });
	settings->setAccessibleName("Ajustes…");
	actions->addStretch();
	swapCamerasButton = button("Intercambiar cámaras", "tcTrayAction", [this] { swapCameras(); });
	swapCamerasButton->setToolTip("Invierte la posición de las dos cámaras sin mover el contenido");
	swapCamerasButton->hide();
	bar->addWidget(swapCamerasButton);
	removeSourceButton = button("Quitar fuente", "tcRemoveSource", [this] {
		const auto scene = editedScene();
		const auto selected = sourcePick->currentData();
		if (scene && selected.isValid()) {
			sourceAction("remove", selected.toLongLong(), str(obs_source_get_uuid(obs_scene_get_source(scene))));
		}
	});
	removeSourceButton->setAccessibleName("Quitar fuente de la escena");
	removeSourceButton->setEnabled(false);
	cards = new QHBoxLayout;
	cards->setSpacing(8);
	trayScroll = new QScrollArea;
	trayScroll->setObjectName("tcTrayScroll");
	trayScroll->setWidgetResizable(true);
	trayScroll->setFrameShape(QFrame::NoFrame);
	trayScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	trayScroll->setFixedHeight(141);
	trayScroll->horizontalScrollBar()->setSingleStep(32);
	sourceStrip = new SourceStrip(trayScroll, cards);
	sourceStrip->setObjectName("tcSourceStrip");
	sourceStrip->setAttribute(Qt::WA_StyledBackground);
	auto strip = new QHBoxLayout(sourceStrip);
	strip->setContentsMargins(1, 1, 1, 1);
	strip->setSizeConstraint(QLayout::SetMinimumSize);
	strip->setSpacing(9);
	trayScroll->setWidget(sourceStrip);
	trayCol->addWidget(trayScroll);
	strip->addLayout(cards);
	empty = new QLabel("Añade una fuente o invita a alguien.");
	empty->setObjectName("tcEmpty");
	empty->setWordWrap(true);
	empty->setMaximumWidth(245);
	strip->addWidget(empty);
	auto *addTile = new QToolButton;
	addTile->setObjectName("tcAddTile");
	addTile->setText("Añadir");
	addTile->setAccessibleName("Añadir a la escena");
	addTile->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
	addTile->setIcon(glyph(Glyph::Plus, QColor("#6354b5")));
	addTile->setIconSize({23, 23});
	addTile->setFixedSize(90, 82);
	addTile->setCursor(Qt::PointingHandCursor);
	addTile->setPopupMode(QToolButton::InstantPopup);
	strip->addWidget(addTile);
	strip->addStretch(1);
	central->addWidget(tray);
	central->addWidget(controlBar);

	dock = new QDockWidget("Mesa de producción", main);
	dock->setObjectName("tcProductionDock");
	dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
	dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	auto brand = new QWidget;
	brand->setObjectName("tcWordmark");
	auto brandRow = new QHBoxLayout(brand);
	brandRow->setContentsMargins(13, 10, 12, 9);
	brandRow->setSpacing(8);
	auto *brandName = new QLabel("Herramientas");
	brandName->setObjectName("tcWordmarkText");
	brandRow->addWidget(brandName);
	brandRow->addStretch();
	auto *dismiss = button({}, "tcCloseTools", [this] { dock->hide(); });
	dismiss->setAccessibleName("Cerrar herramientas");
	dismiss->setIcon(glyph(Glyph::Close));
	dismiss->setFixedSize(24, 24);
	brandRow->addWidget(dismiss);
	connect(toolsToggle, &QPushButton::toggled, this, [this](bool open) {
		dock->setVisible(open);
		if (open)
			main->resizeDocks({dock}, {220}, Qt::Horizontal);
	});
	connect(dock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
		const QSignalBlocker block(toolsToggle);
		toolsToggle->setChecked(visible);
	});
	dock->setTitleBarWidget(brand);

	auto scroll = new QScrollArea;
	scroll->setObjectName("tcSideScroll");
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto side = new QWidget;
	side->setObjectName("tcSidebar");
	auto col = new QVBoxLayout(side);
	col->setContentsMargins(12, 6, 12, 12);
	col->setSpacing(3);
	auto rule = [&] {
		auto line = new QFrame;
		line->setObjectName("tcRule");
		line->setFixedHeight(1);
		col->addSpacing(4);
		col->addWidget(line);
		col->addSpacing(4);
	};
	auto link = [&](const QString &label, const QString &accessible, Glyph icon, std::function<void()> action,
			const char *object = "tcSourceLink") {
		auto b = button(label, object, action);
		b->setAccessibleName(accessible);
		b->setToolTip(accessible);
		b->setIcon(glyph(icon));
		b->setIconSize({18, 18});
		b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		col->addWidget(b);
		return b;
	};
	virtualCamera = link("Iniciar cámara virtual", "Iniciar cámara virtual", Glyph::Camera, [this] {
		if (obs_frontend_virtualcam_active())
			obs_frontend_stop_virtualcam();
		else if (main->VCamEnabled())
			obs_frontend_start_virtualcam();
		updateVirtualCameraButton();
	}, "tcVirtualCamera");
	updateVirtualCameraButton();
	rule();
	auto *addInput = new QToolButton;
	addInput->setObjectName("tcSideMore");
	addInput->setText("Añadir fuente");
	addInput->setAccessibleName("Añadir fuente");
	addInput->setIcon(glyph(Glyph::Plus));
	addInput->setIconSize({18, 18});
	addInput->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	addInput->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	addInput->setPopupMode(QToolButton::InstantPopup);
	auto *sourceMenu = new QMenu(addInput);
	sourceMenu->addAction("Cámara…", this, [this] { capture(Capture::Camera); });
	sourceMenu->addAction("Micrófono…", this, [this] { capture(Capture::Microphone); });
	sourceMenu->addAction("Foto, video o audio…", this, [this] { file(); });
	sourceMenu->addAction("Pantalla…", this, [this] { capture(Capture::Display); });
	sourceMenu->addAction("Ventana…", this, [this] { capture(Capture::Window); });
	addInput->setMenu(sourceMenu);
	addTile->setMenu(sourceMenu);
	col->addWidget(addInput);
	link("Mezclador de audio", "Abrir mezclador de audio", Glyph::Sound, [this] { showQuickMixer(true); });
	buildPersonalTools(col);
	rule();
	rail = new QScrollArea;
	rail->setObjectName("tcRail");
	rail->setWidgetResizable(true);
	rail->setFrameShape(QFrame::NoFrame);
	rail->setFixedWidth(86);
	rail->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *shortcuts = new QWidget;
	shortcuts->setObjectName("tcShortcuts");
	auto *buttons = new QVBoxLayout(shortcuts);
	buttons->setContentsMargins(5, 7, 5, 7);
	buttons->setSpacing(3);
	auto railButton = [this, buttons](const QString &title, const QString &description, Glyph icon,
					  std::function<void()> handler, QToolButton *existing = nullptr) {
		auto *item = existing ? existing : new QToolButton;
		item->setObjectName("tcRailButton");
		item->setAccessibleName(description);
		item->setToolTip(description);
		item->setText(title);
		item->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
		item->setIcon(glyph(icon, QColor("#4d526b")));
		item->setIconSize({21, 21});
		item->setFixedHeight(54);
		item->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
		item->setCursor(Qt::PointingHandCursor);
		if (handler)
			connect(item, &QToolButton::clicked, this, std::move(handler));
		buttons->addWidget(item);
		return item;
	};
	chatAction = railButton("Chat", "Comentarios", Glyph::Comments, {});
	chatAction->setCheckable(true);
	connect(chatAction, &QToolButton::toggled, this, [this](bool show) {
		if (show)
			tchurch_broadcast_open_service("chat");
		else if (auto *comments = main->findChild<QDockWidget *>("tcPrivateCommentsDock"))
			comments->close();
	});
	railButton("Archivos", "Biblioteca multimedia", Glyph::Folder, [] { tchurch_broadcast_open_service("media"); });
	railButton("Plantillas", "Plantillas", Glyph::Templates, [] { tchurch_broadcast_open_service("templates"); });
	railButton("Música", "Música del programa", Glyph::Music, {}, musicButton);
	railButton("Audios", "Biblioteca de audios", Glyph::Headphones,
		   [] { tchurch_broadcast_open_service("audios"); });
	railButton("Efectos", "Conectar animaciones de Social Stream Ninja", Glyph::Effects,
		   [this] { connectStreamService(StreamTool::Animations); });
	railButton("Weezyx", "Conectar Weezyx en esta escena", Glyph::Mic,
		   [this] { connectStreamService(StreamTool::Weezyx); });
	buttons->addStretch(1);
	rail->setWidget(shortcuts);
	main->findChild<QWidget *>("canvasEditor")->layout()->addWidget(rail);
	const std::pair<const char *, const char *> services[] = {{"Mi cuenta", "account"},
								  {"Agenda", "agenda"},
								  {"Comentarios", "chat"},
								  {"Invitados", "guests"},
								  {"Teleprompter privado", "prompter"},
								  {"Plantillas", "templates"},
								  {"Biblioteca multimedia", "media"},
								  {"Destinos de emisión", "destinations"},
								  {"Miembros", "members"},
								  {"Webinars", "webinars"}};
	auto serviceMore = new QToolButton;
	serviceMore->setObjectName("tcSideMore");
	serviceMore->setText("Más herramientas");
	serviceMore->setAccessibleName("Más herramientas");
	serviceMore->setIcon(glyph(Glyph::More));
	serviceMore->setIconSize({17, 17});
	serviceMore->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	serviceMore->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	serviceMore->setPopupMode(QToolButton::InstantPopup);
	auto moreServices = new QMenu(serviceMore);
	for (auto entry : services) {
		moreServices->addAction(QString::fromUtf8(entry.first), this,
					[entry] { tchurch_broadcast_open_service(entry.second); });
	}
	serviceMore->setMenu(moreServices);
	col->addWidget(serviceMore);
	col->addStretch();
	auto details = new QToolButton;
	details->setObjectName("tcDetails");
	details->setText("Ajustes de la fuente");
	details->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	details->setArrowType(Qt::RightArrow);
	details->setCheckable(true);
	details->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	col->addWidget(details);
	auto advancedSource = new QWidget;
	auto inputs = new QVBoxLayout(advancedSource);
	inputs->setContentsMargins(0, 2, 0, 3);
	inputs->setSpacing(4);
	sourcePick = new QComboBox;
	sourcePick->setObjectName("tcSources");
	sourcePick->setAccessibleName("Fuente seleccionada");
	sourcePick->setMinimumContentsLength(13);
	sourcePick->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	inputs->addWidget(sourcePick);
	connect(sourcePick, &QComboBox::activated, this, [this](int i) {
		auto scene = editedScene();
		if (!scene) {
			return;
		}
		auto id = sourcePick->itemData(i).toLongLong();
		for (const auto &entry : sceneItems(scene)) {
			if (entry.id == id && entry.visible && presentation(entry)) {
				OBSDataAutoRelease metadata = obs_source_get_private_settings(obs_scene_get_source(scene));
				obs_data_set_string(metadata, contentChoice, entry.uuid.toUtf8().constData());
				break;
			}
		}
		obs_scene_enum_items(
			scene,
			[](obs_scene_t *, obs_sceneitem_t *item, void *ctx) {
				obs_sceneitem_select(item, obs_sceneitem_get_id(item) == *static_cast<qint64 *>(ctx));
				return true;
			},
			&id);
		transport->refresh();
		refresh();
	});
	inputs->addWidget(button("Propiedades…", "tcProperties",
				 [this] { sourceAction("properties", sourcePick->currentData().toLongLong()); }));
	sidebarFraming = button("Encuadrar", "tcEdit");
	sidebarFraming->setCheckable(true);
	connect(sidebarFraming, &QPushButton::toggled, this, &Desk::setFraming);
	inputs->addWidget(sidebarFraming);
	muteSelected = button("Silenciar audio de la fuente", "tcMuteSelected",
			      [this] { sourceAction("mute", sourcePick->currentData().toLongLong()); });
	inputs->addWidget(muteSelected);
	inputs->addWidget(removeSourceButton);
	advancedSource->hide();
	col->addWidget(advancedSource);
	connect(details, &QToolButton::toggled, this, [details, advancedSource](bool open) {
		details->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
		advancedSource->setVisible(open);
	});
	auto advanced = button("Mesa avanzada de OBS", "tcAdvanced", [this] { showGuided(false); });
	advanced->setIcon(glyph(Glyph::Sliders));
	advanced->setIconSize({15, 15});
	col->addWidget(advanced);
	scroll->setWidget(side);
	dock->setWidget(scroll);
	main->addDockWidget(Qt::LeftDockWidgetArea, dock);
	auto menu = main->menuBar()->addMenu("Tchurch Studio");
	menu->addAction("Inicio", this, [] { tchurch_open_home(); });
	auto guidedAction = menu->addAction("Mesa guiada", this, [this] { showGuided(true); });
	guidedAction->setShortcut(QKeySequence("Ctrl+Shift+G"));
	menu->addAction("Mesa avanzada de OBS", this, [this] { showGuided(false); });
	menu->addSeparator();
	for (auto entry : services) {
		menu->addAction(QString::fromUtf8(entry.first), this,
				[entry] { tchurch_broadcast_open_service(entry.second); });
	}
}
} // namespace

void InstallTchurchProduction(OBSBasic *main)
{
	new Desk(main);
	QTimer::singleShot(0, main, [main] {
		if (main->isVisible()) {
			tchurch_open_home();
		}
	});
}


extern "C" void tchurch_arrange_guest_scene(obs_scene_t *scene, int64_t guestItemId)
{
	if (scene && obs_scene_find_sceneitem_by_id(scene, guestItemId)) {
		arrangeVisibleParts(scene, true, guestItemId);
	}
}

extern "C" void tchurch_show_prepared_scene(const char *uuid)
{
	const auto target = str(uuid);
	if (target.isEmpty()) {
		return;
	}
	QMetaObject::invokeMethod(qApp, [target] {
		auto *main = static_cast<QWidget *>(obs_frontend_get_main_window());
		if (main) {
			if (auto *desk = main->property("tchurchGuidedDesk").value<QObject *>()) {
				static_cast<Desk *>(desk)->showPrepared(target);
			}
		}
	}, Qt::QueuedConnection);
}
