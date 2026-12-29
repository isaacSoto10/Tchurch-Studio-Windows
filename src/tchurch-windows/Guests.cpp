// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "../widgets/TchurchProduction.hpp"
#include <obs-frontend-api.h>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QFormLayout>
#include <QPushButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QUrlQuery>
#include <QUuid>

namespace tcwin {
namespace {
QString randomName()
{
	return QUuid::createUuid().toString(QUuid::Id128);
}
QUrl link(const QString &id, const QString &stream = {}, bool viewer = false)
{
	QUrl u("https://vdo.ninja/");
	QUrlQuery q;
	q.addQueryItem(stream.isEmpty() ? "director" : "room", id);
	if (!stream.isEmpty()) {
		q.addQueryItem(viewer ? "view" : "push", stream);
		if (viewer) {
			q.addQueryItem("solo", {});
			q.addQueryItem("cleanoutput", {});
			q.addQueryItem("autostart", {});
		}
	}
	u.setQuery(q);
	return u;
}
QString read(obs_data_t *data, const char *key)
{
	return QString::fromUtf8(obs_data_get_string(data, key));
}
} // namespace

void guests(QMainWindow *window)
{
	OBSSourceAutoRelease current = obs_frontend_get_current_scene();
	auto *scene = current ? obs_scene_from_source(current) : nullptr;
	if (!scene) {
		return;
	}
	OBSDataAutoRelease details = obs_source_get_private_settings(current);
	QString room = read(details, "tchurch_guest_room");
	if (room.isEmpty()) {
		room = randomName();
	}
	QDialog d(window);
	d.setWindowTitle("Invitados · VDO.Ninja");
	d.setMinimumWidth(485);
	auto *l = new QVBoxLayout(&d);
	auto tip = [&](const QString &t) {
		auto *label = new QLabel(t);
		label->setTextFormat(Qt::PlainText);
		label->setWordWrap(true);
		l->addWidget(label);
		return label;
	};
	tip("Cada invitado recibe un enlace distinto. Usa la sala de dirección para conversar en privado antes de mostrarlo.");
	auto *r = new QHBoxLayout;
	l->addLayout(r);
	auto *name = new QLineEdit;
	name->setPlaceholderText("Nombre del invitado");
	name->setMaxLength(48);
	r->addWidget(name);
	auto *add = new QPushButton("Crear y copiar enlace");
	r->addWidget(add);
	auto *list = new QListWidget;
	l->addWidget(list);
	auto *actions = new QHBoxLayout;
	l->addLayout(actions);
	auto *copy = new QPushButton("Copiar invitación");
	auto *director = new QPushButton("Sala y chat privado ↗");
	actions->addWidget(copy);
	actions->addWidget(director);
	auto *status = tip(
		"Se añade una tarjeta oculta y silenciada. Cuando esté listo, pulsa su tarjeta para mostrarlo y activa su micrófono. Comparte el enlace solo con esa persona.");
	auto *close = new QPushButton("Cerrar");
	l->addWidget(close);
	auto existing = [&](obs_sceneitem_t *item) {
		auto *src = obs_sceneitem_get_source(item);
		OBSDataAutoRelease data = obs_source_get_private_settings(src);
		auto id = read(data, "tchurch_windows_guest");
		if (!id.isEmpty() && read(data, "tchurch_guest_room") == room) {
			auto *entry = new QListWidgetItem(QString::fromUtf8(obs_source_get_name(src)), list);
			entry->setData(Qt::UserRole, id);
		}
	};
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *p) {
			(*static_cast<decltype(existing) *>(p))(item);
			return true;
		},
		&existing);
	if (list->count()) {
		list->setCurrentRow(0);
	}
	copy->setEnabled(list->count() > 0);
	auto keep = [&] {
		obs_data_set_string(details, "tchurch_guest_room", room.toUtf8().constData());
		obs_frontend_save();
	};
	auto invite = [&] {
		if (!list->currentItem()) {
			return;
		}
		QApplication::clipboard()->setText(
			link(room, list->currentItem()->data(Qt::UserRole).toString()).toString(QUrl::FullyEncoded));
		status->setText("Invitación copiada. Envíala en privado. El invitado entra fuera de Programa.");
	};
	QObject::connect(copy, &QPushButton::clicked, &d, invite);
	QObject::connect(director, &QPushButton::clicked, &d, [&] {
		keep();
		QDesktopServices::openUrl(link(room));
	});
	QObject::connect(add, &QPushButton::clicked, &d, [&] {
		OBSSourceAutoRelease latest = obs_frontend_get_current_scene();
		if (latest.Get() != current.Get() || obs_source_removed(current)) {
			status->setText("Cambiaste de escena. Abre de nuevo Invitados.");
			return;
		}
		if (name->text().trimmed().isEmpty()) {
			status->setText("Escribe el nombre del invitado.");
			return;
		}
		auto id = randomName();
		auto label = "Invitado · " + name->text().simplified();
		OBSSourceAutoRelease duplicate = obs_get_source_by_name(label.toUtf8().constData());
		if (duplicate) {
			status->setText("Ese nombre ya está en uso. Elige otro o copia su enlace.");
			return;
		}
		OBSDataAutoRelease config = obs_data_create();
		obs_data_set_string(config, "url", link(room, id, true).toEncoded().constData());
		obs_data_set_int(config, "width", 1280);
		obs_data_set_int(config, "height", 720);
		obs_data_set_bool(config, "reroute_audio", true);
		obs_data_set_bool(config, "shutdown", true);
		obs_data_set_int(config, "webpage_control_level", 0);
		OBSSourceAutoRelease guest =
			obs_source_create("browser_source", label.toUtf8().constData(), config, nullptr);
		if (!guest || obs_obj_invalid(guest)) {
			status->setText("No se pudo crear el receptor web.");
			return;
		}
		obs_source_set_muted(guest, true);
		obs_source_set_monitoring_type(guest, OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT);
		OBSDataAutoRelease data = obs_source_get_private_settings(guest);
		obs_data_set_string(data, "tchurch_windows_guest", id.toUtf8().constData());
		obs_data_set_string(data, "tchurch_guest_room", room.toUtf8().constData());
		obs_data_set_string(data, "tchurch_guest_mode", "video");
		obs_sceneitem_t *item = nullptr;
		auto insert = [&] {
			item = obs_scene_add(scene, guest);
			if (!item) {
				return;
			}
			obs_sceneitem_set_visible(item, false);
			OBSDataAutoRelease meta = obs_sceneitem_get_private_settings(item);
			obs_data_set_string(meta, "tchurch_role", "person");
		};
		obs_scene_atomic_update(
			scene, [](void *ptr, obs_scene_t *) { (*static_cast<decltype(insert) *>(ptr))(); }, &insert);
		if (!item) {
			obs_source_remove(guest);
			status->setText("No se pudo añadir a la fila.");
			return;
		}
		keep();
		existing(item);
		list->setCurrentRow(list->count() - 1);
		copy->setEnabled(true);
		name->clear();
		invite();
	});
	QObject::connect(close, &QPushButton::clicked, &d, &QDialog::accept);
	d.exec();
}
} // namespace tcwin
