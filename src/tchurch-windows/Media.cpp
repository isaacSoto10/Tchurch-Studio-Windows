// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "../tchurch-services/TchurchBroadcastServices.h"
#include "../widgets/TchurchHostControls.hpp"
#include "../widgets/TchurchPersonalVoice.hpp"
#include "../widgets/TchurchPersonalMusic.hpp"
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <QApplication>
#include <QStatusBar>
#include <QPointer>
#include <QSettings>
#include <QUrl>
#include "../productor/NormalBus.hpp"
#include "../productor/Bandeja.hpp"

namespace tcwin {
namespace {
using productor::Bandeja;
using productor::Elemento;
using productor::NormalBus;

class Media;
QPointer<Media> media;
quint64 revision = 0;
QString currentReference;

class Media final : public QObject {
	QMainWindow *main;
	QTimer clock;
	QString collection;
	bool closing = false;
	QElapsedTimer loading;

	QString collectionName() const
	{
		char *raw = obs_frontend_get_current_scene_collection();
		const auto name = QString::fromUtf8(raw ? raw : "");
		bfree(raw);
		return name;
	}
	void clear()
	{
		clock.stop();
		collection.clear();
		++revision;
		currentReference.clear();
		bus.cerrar();
		tchurch::PersonalVoice::stop();
		tray->restaurar({});
	}
	void load()
	{
		if (closing) {
			return;
		}
		collection = collectionName();
		tray->restaurar(collection);
		clock.start(125);
	}
	void tick()
	{
		if (closing || !obs_initialized()) {
			return;
		}
		bus.ajustar();
		auto *video = bus.pelicula();
		if (video) {
			const auto state = obs_source_media_get_state(video);
			if (state == OBS_MEDIA_STATE_ENDED || state == OBS_MEDIA_STATE_ERROR ||
			    (state == OBS_MEDIA_STATE_STOPPED && loading.isValid() && loading.elapsed() > 1500)) {
				bus.quitarVideo();
				note(state == OBS_MEDIA_STATE_ERROR ? "El video no se pudo reproducir."
								    : "Terminó el video.");
			}
		}
		tray->sincronizar();
	}
	static void event(obs_frontend_event type, void *user)
	{
		auto *self = static_cast<Media *>(user);
		if (self->closing) {
			return;
		}
		switch (type) {
		case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
		case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
			self->clear();
			break;
		case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		case OBS_FRONTEND_EVENT_FINISHED_LOADING:
			self->load();
			break;
		case OBS_FRONTEND_EVENT_SCENE_CHANGED:
			self->bus.quitarVideo();
			self->tray->sincronizar();
			break;
		case OBS_FRONTEND_EVENT_EXIT:
			self->closing = true;
			self->clear();
			tchurch_broadcast_shutdown_services();
			break;
		default:
			break;
		}
	}
	void take(const Elemento &item, bool duo)
	{
		if (closing || collection.isEmpty() || collectionName() != collection || !item.vigente()) {
			return;
		}
		OBSSourceAutoRelease scene = obs_frontend_get_current_scene();
		auto *actual = scene ? obs_scene_from_source(scene) : nullptr;
		if (!actual) {
			return;
		}
		auto host = tchurch::hostControls(actual);
		auto *camera = duo && host.camera ? obs_sceneitem_get_source(host.camera) : nullptr;
		if (duo && (!camera || !obs_source_showing(camera) || !obs_source_get_width(camera))) {
			note("Activa la cámara o usa la tarjeta a pantalla completa.");
			return;
		}
		if (!bus.video(item.usar(), duo, camera, monitorMedia(), item.visualFijo())) {
			note("No se pudo cambiar el plano. El plano anterior se conserva.");
			return;
		}
		loading.restart();
		note(item.nombre() + (duo ? " · junto a la cámara" : " · en Programa"));
	}

public:
	NormalBus bus;
	Bandeja *tray;
	explicit Media(QMainWindow *window) : QObject(window), main(window)
	{
		NormalBus::registrar();
		tray = new Bandeja(
			main, this, QCoreApplication::applicationDirPath() + "/PrepararMedio.exe",
			QStandardPaths::writableLocation(QStandardPaths::MoviesLocation), folder() + "/medios.json",
			folder() + "/Musica", [this](const Elemento &e, bool cam, bool) { take(e, cam); },
			[this] {
				bus.quitarVideo();
				note("Recurso retirado de Programa.");
			},
			[this] { return bus.rutaEnPantalla(); }, [this] { return bus.enDuo(); },
			[](const QString &message) { note(message); });
		connect(&clock, &QTimer::timeout, this, [this] { tick(); });
		obs_frontend_add_event_callback(event, this);
		load();
	}
	~Media() override
	{
		if (!closing && obs_initialized()) {
			obs_frontend_remove_event_callback(event, this);
			clear();
		}
	}
};
} // namespace

void installDesk(QMainWindow *main)
{
	if (!media) {
		media = new Media(main);
	}
}
void note(const QString &text)
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	if (main) {
		main->statusBar()->showMessage(text, 6000);
	}
}
QString retireMusic(int index, const QString &title)
{
	if (!media) {
		return "El estudio está cerrado.";
	}
	const auto s = tchurch::PersonalMusic::status();
	if (s.playing && s.selected == index) {
		return "Pausa esta canción para retirarla.";
	}
	return media->tray->retirarPista(index, title);
}
void pickMedia(bool audio)
{
	if (media) {
		media->tray->abrir(audio);
	}
}
void addMedia(const QStringList &files)
{
	if (media) {
		media->tray->agregar(files);
	}
}
bool takeLayout(bool duo)
{
	if (!media || !media->tray->seleccion()) {
		return false;
	}
	media->tray->tomarActual(duo);
	return !media->bus.rutaEnPantalla().isEmpty();
}
bool returnToCamera()
{
	if (!media || media->bus.rutaEnPantalla().isEmpty()) {
		return false;
	}
	media->bus.volverAlConductor();
	media->tray->sincronizar();
	return true;
}
OBSSource playback()
{
	return media ? OBSSource(media->bus.pelicula()) : OBSSource{};
}
bool graphic(const QUrl &url)
{
	if (!media || !media->bus.graficos(QString::fromUtf8(url.toEncoded()))) {
		return false;
	}
	++revision;
	const QUrlQuery params(url);
	currentReference = params.queryItemValue("kind") == "bible" ? params.queryItemValue("title", QUrl::FullyDecoded)
								    : QString{};
	return true;
}
quint64 graphicRevision()
{
	return revision;
}
QString currentPassage()
{
	return currentReference;
}
void hideGraphic()
{
	++revision;
	currentReference.clear();
	if (media) {
		media->bus.graficos("about:blank");
	}
}
} // namespace tcwin
