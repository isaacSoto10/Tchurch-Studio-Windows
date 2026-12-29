// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "Account.hpp"
#include "../tchurch-services/TchurchBroadcastServices.h"
#include <obs-frontend-api.h>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QComboBox>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QDialog>
#include <QAction>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QListWidget>
#include <QTimer>
#include <QLineEdit>
#include <QMessageBox>
#include <QUuid>
#include <QRegularExpression>
#include <QUrl>
#include <QCheckBox>
#include <atomic>
#include <algorithm>
#include <QSignalBlocker>
#include <map>
#include <memory>
#include <cstring>

namespace tcwin {
namespace {
enum class Phase { Ready, Starting, Live, Reconnecting, Stopping, Failed };
struct Destination {
	OBSServiceAutoRelease service;
	OBSOutputAutoRelease output;
	std::atomic<Phase> phase{Phase::Ready};
	std::atomic<int> reason{0};
	static void start(void *raw, calldata_t *) { static_cast<Destination *>(raw)->phase = Phase::Live; }
	static void ending(void *raw, calldata_t *) { static_cast<Destination *>(raw)->phase = Phase::Stopping; }
	static void retry(void *raw, calldata_t *) { static_cast<Destination *>(raw)->phase = Phase::Reconnecting; }
	static void stopped(void *raw, calldata_t *data)
	{
		auto *self = static_cast<Destination *>(raw);
		int code = int(calldata_int(data, "code"));
		self->reason = code;
		self->phase = code == OBS_OUTPUT_SUCCESS ? Phase::Ready : Phase::Failed;
	}
	bool active() const
	{
		auto s = phase.load();
		return output && (s == Phase::Live || s == Phase::Starting || s == Phase::Reconnecting ||
				  s == Phase::Stopping || obs_output_active(output));
	}
	void callbacks(bool on)
	{
		auto fn = on ? signal_handler_connect : signal_handler_disconnect;
		auto *handler = obs_output_get_signal_handler(output);
		fn(handler, "start", start, this);
		fn(handler, "stopping", ending, this);
		fn(handler, "stop", stopped, this);
		fn(handler, "reconnect", retry, this);
		fn(handler, "reconnect_success", start, this);
	}
	~Destination()
	{
		if (output) {
			callbacks(false);
			if (active()) {
				obs_output_force_stop(output);
			}
		}
	}
	QString status() const
	{
		switch (phase.load()) {
		case Phase::Ready:
			return "Listo";
		case Phase::Starting:
			return "Conectando…";
		case Phase::Live:
			return obs_output_get_total_bytes(output) > 0 ? "Enviando señal" : "Conectado";
		case Phase::Reconnecting:
			return "Reconectando…";
		case Phase::Stopping:
			return "Finalizando…";
		case Phase::Failed:
			if (reason.load() == OBS_OUTPUT_INVALID_STREAM) {
				return "Revisa la clave y el servidor";
			}
			if (reason.load() == OBS_OUTPUT_CONNECT_FAILED) {
				return "No se pudo conectar";
			}
			return "Falló la salida";
		}
		return {};
	}
};
struct Manager {
	QString roomKey = "default";
	OBSEncoderAutoRelease video, audio;
	std::map<QString, std::unique_ptr<Destination>> outputs;
	unsigned long count() const
	{
		unsigned long n = 0;
		for (const auto &p : outputs) {
			if (p.second->active()) {
				++n;
			}
		}
		return n;
	}
	void teardown()
	{
		outputs.clear();
		video = nullptr;
		audio = nullptr;
	}
	void cleanup()
	{
		if (count()) {
			return;
		}
		for (auto it = outputs.begin(); it != outputs.end();) {
			if (it->second->phase == Phase::Ready) {
				it = outputs.erase(it);
			} else {
				++it;
			}
		}
		if (outputs.empty()) {
			video = nullptr;
			audio = nullptr;
		}
	}
	bool enable()
	{
		if (video && audio) {
			return true;
		}
		if (!obs_get_audio() || !obs_get_video()) {
			return false;
		}
		OBSDataAutoRelease v = obs_data_create(), a = obs_data_create();
		obs_data_set_string(v, "rate_control", "CBR");
		obs_data_set_int(v, "bitrate", 4500);
		obs_data_set_int(v, "keyint_sec", 2);
		obs_data_set_string(v, "preset", "veryfast");
		obs_data_set_int(a, "bitrate", 160);
		video = obs_video_encoder_create("obs_x264", "Tchurch · destinos H.264", v, nullptr);
		audio = obs_audio_encoder_create("ffmpeg_aac", "Tchurch · destinos AAC", a, 0, nullptr);
		if (!video || !audio) {
			video = nullptr;
			audio = nullptr;
			return false;
		}
		obs_encoder_set_video(video, obs_get_video());
		obs_encoder_set_audio(audio, obs_get_audio());
		return true;
	}
	bool start(const QString &id)
	{
		auto &link = outputs[id];
		if (link && link->active()) {
			return true;
		}
		link = std::make_unique<Destination>();
		auto raw = secret("RTMP/" + id);
		auto obj = QJsonDocument::fromJson(raw).object();
		raw.fill(0);
		QString server = obj["server"].toString();
		QString key = obj["key"].toString();
		if (server.isEmpty() || key.isEmpty() || !enable()) {
			link->phase = Phase::Failed;
			return false;
		}
		OBSDataAutoRelease data = obs_data_create();
		obs_data_set_string(data, "server", server.toUtf8().constData());
		obs_data_set_string(data, "key", key.toUtf8().constData());
		const auto label = ("Tchurch · " + id).toUtf8();
		link->service = obs_service_create("rtmp_custom", label.constData(), data, nullptr);
		link->output = obs_output_create("rtmp_output", label.constData(), nullptr, nullptr);
		if (!link->output || !link->service) {
			link->phase = Phase::Failed;
			return false;
		}
		obs_output_set_video_encoder(link->output, video);
		obs_output_set_audio_encoder(link->output, audio, 0);
		obs_output_set_service(link->output, link->service);
		obs_output_set_reconnect_settings(link->output, 4, 4);
		link->phase = Phase::Starting;
		link->callbacks(true);
		if (!obs_output_start(link->output)) {
			link->phase = Phase::Failed;
			return false;
		}
		return true;
	}
	void stop(const QString &id)
	{
		auto i = outputs.find(id);
		if (i != outputs.end() && i->second->active() && i->second->phase != Phase::Stopping) {
			i->second->phase = Phase::Stopping;
			obs_output_stop(i->second->output);
		}
	}
	bool busy(const QString &id) const
	{
		auto i = outputs.find(id);
		return i != outputs.end() && i->second->active();
	}
	QString label(const QString &id) const { return prefs().value("destinations/title/" + id).toString(); }
	QStringList keys() const { return prefs().value("destinations/list").toStringList(); }
	QString selectionKey() const { return "destinations/pick/" + roomKey; }
	QStringList selected() const
	{
		auto valid = keys();
		auto pick = prefs().value(selectionKey()).toStringList();
		for (int i = pick.size() - 1; i >= 0; --i) {
			if (!valid.contains(pick[i])) {
				pick.removeAt(i);
			}
		}
		pick.removeDuplicates();
		return pick;
	}
};
Manager manager;
QMainWindow *parentWindow()
{
	return static_cast<QMainWindow *>(obs_frontend_get_main_window());
}
bool confirm(const QString &title, const QString &question, const QString &action)
{
	QMessageBox box(QMessageBox::Question, title, question, QMessageBox::Cancel, parentWindow());
	box.setTextFormat(Qt::PlainText);
	auto *yes = box.addButton(action, QMessageBox::AcceptRole);
	box.setDefaultButton(QMessageBox::Cancel);
	box.exec();
	return box.clickedButton() == yes;
}

bool edit(QWidget *parent, QString id)
{
	if (manager.busy(id)) {
		return false;
	}
	QDialog d(parent);
	d.setWindowTitle(id.isEmpty() ? "Añadir destino" : "Editar destino");
	d.setMinimumWidth(450);
	auto *l = new QFormLayout(&d);
	auto *platform = new QComboBox;
	platform->addItem("YouTube", "rtmps://a.rtmps.youtube.com:443/live2");
	platform->addItem("Facebook", "rtmps://rtmp-api.facebook.com:443/rtmp/");
	platform->addItem("RTMP personalizado", "");
	auto *name = new QLineEdit;
	name->setMaxLength(80);
	auto *server = new QLineEdit;
	server->setMaxLength(700);
	server->setPlaceholderText("rtmps://…");
	auto *key = new QLineEdit;
	key->setMaxLength(800);
	key->setEchoMode(QLineEdit::Password);
	key->setPlaceholderText("Clave de transmisión");
	l->addRow("Plataforma", platform);
	l->addRow("Nombre", name);
	l->addRow("Servidor", server);
	l->addRow("Clave", key);
	auto *tip = new QLabel(
		"La clave y el servidor se guardan en las credenciales de Windows. Para Facebook o YouTube, crea el evento en esa plataforma y comprueba la audiencia.");
	tip->setTextFormat(Qt::PlainText);
	tip->setWordWrap(true);
	l->addRow(tip);
	auto refresh = [&] {
		server->setEnabled(platform->currentIndex() == 2);
		server->setText(platform->currentData().toString());
		name->setText(platform->currentText());
		key->clear();
	};
	QObject::connect(platform, &QComboBox::currentIndexChanged, &d, refresh);
	refresh();
	if (!id.isEmpty()) {
		auto data = QJsonDocument::fromJson(secret("RTMP/" + id)).object();
		int i = platform->findData(data["server"].toString());
		platform->setCurrentIndex(i < 0 ? 2 : i);
		name->setText(manager.label(id));
		server->setText(data["server"].toString());
		key->setText(data["key"].toString());
	}
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
	l->addRow(buttons);
	buttons->button(QDialogButtonBox::Save)->setText("Guardar");
	QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
		const QUrl url(server->text().trimmed(), QUrl::StrictMode);
		auto label = name->text().simplified();
		if (!url.isValid() || (url.scheme() != "rtmp" && url.scheme() != "rtmps") || url.host().isEmpty() ||
		    !url.userInfo().isEmpty() || url.hasFragment() || key->text().trimmed().isEmpty() ||
		    label.isEmpty()) {
			tip->setText("Escribe un nombre, un servidor RTMP o RTMPS y su clave.");
			return;
		}
		if (label.contains("://") || label.contains(key->text().trimmed())) {
			tip->setText("Usa un nombre sin claves ni enlaces.");
			return;
		}
		if (url.scheme() == "rtmp" &&
		    !confirm("Servidor sin cifrado",
			     "Con RTMP, la clave y el video viajan sin cifrar. Usa RTMPS si tu servicio lo permite.",
			     "Guardar RTMP")) {
			return;
		}
		if (id.isEmpty()) {
			id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		}
		auto values =
			QJsonDocument(QJsonObject{{"server", server->text().trimmed()}, {"key", key->text().trimmed()}})
				.toJson(QJsonDocument::Compact);
		bool written = setSecret("RTMP/" + id, values);
		values.fill(0);
		if (!written) {
			tip->setText("Windows no pudo guardar el destino.");
			return;
		}
		auto cfg = prefs();
		auto ids = manager.keys();
		if (!ids.contains(id)) {
			ids << id;
		}
		cfg.setValue("destinations/list", ids);
		cfg.setValue("destinations/title/" + id, label);
		key->clear();
		d.accept();
	});
	return d.exec() == QDialog::Accepted;
}

bool launch(const QStringList &ids)
{
	if (ids.isEmpty()) {
		return false;
	}
	auto room = manager.roomKey;
	QStringList labels;
	for (auto &id : ids) {
		if (!manager.busy(id)) {
			labels << "• " + manager.label(id);
		}
	}
	if (labels.isEmpty()) {
		return false;
	}
	auto text = "Se enviará el programa actual con la mezcla de la pista 1 a\n\n" + labels.join("\n") +
		    "\n\nComprueba el evento y la privacidad de cada plataforma antes de continuar.";
	if (!confirm("¿Salir al aire?", text, "Transmitir ahora") || room != manager.roomKey) {
		return false;
	}
	int failures = 0;
	for (auto &id : ids) {
		if (!manager.keys().contains(id) || !manager.start(id)) {
			++failures;
		}
	}
	if (failures) {
		QMessageBox::warning(
			parentWindow(), "Destinos",
			"No se pudieron iniciar todas las salidas. Revisa el estado individual en Destinos.");
	}
	return true;
}
} // namespace
void showOutputs()
{
	QDialog d(parentWindow());
	d.setMinimumWidth(560);
	d.setWindowTitle("Destinos de emisión");
	auto *layout = new QVBoxLayout(&d);
	auto *label = new QLabel(
		"Marca las plataformas que recibirán la misma mezcla de Programa. Esta selección se conserva en el estudio.");
	label->setTextFormat(Qt::PlainText);
	label->setWordWrap(true);
	layout->addWidget(label);
	auto *list = new QListWidget;
	list->setMinimumHeight(170);
	layout->addWidget(list);
	auto *tools = new QHBoxLayout;
	layout->addLayout(tools);
	auto *add = new QPushButton("Añadir destino…");
	auto *editButton = new QPushButton("Editar");
	auto *remove = new QPushButton("Quitar");
	auto *settings = new QPushButton("Ajustes de OBS…");
	for (auto *b : {add, editButton, remove, settings}) {
		b->setAutoDefault(false);
		tools->addWidget(b);
	}
	auto *live = new QLabel;
	live->setTextFormat(Qt::PlainText);
	layout->addWidget(live);
	auto *actions = new QHBoxLayout;
	layout->addLayout(actions);
	auto *start = new QPushButton("Transmitir…");
	auto *stop = new QPushButton("Detener elegido");
	auto *all = new QPushButton("Detener todos");
	auto *close = new QPushButton("Cerrar");
	for (auto *b : {start, stop, all, close}) {
		b->setAutoDefault(false);
		actions->addWidget(b);
	}
	auto selectedId = [&]() {
		auto *item = list->currentItem();
		return item ? item->data(Qt::UserRole).toString() : QString();
	};
	auto refresh = [&] {
		const QSignalBlocker block(list);
		manager.cleanup();
		for (int i = 0; i < list->count(); ++i) {
			auto *row = list->item(i);
			auto id = row->data(Qt::UserRole).toString();
			auto it = manager.outputs.find(id);
			auto state = it == manager.outputs.end() ? QStringLiteral("Listo") : it->second->status();
			row->setText(manager.label(id) + "     ·     " + state);
		}
		auto id = selectedId();
		bool mutableItem = !id.isEmpty() && !manager.busy(id);
		editButton->setEnabled(mutableItem);
		remove->setEnabled(mutableItem);
		stop->setEnabled(manager.busy(id));
		all->setEnabled(manager.count() > 0);
		auto group = manager.selected();
		start->setEnabled(
			std::any_of(group.cbegin(), group.cend(), [](const QString &i) { return !manager.busy(i); }));
		live->setText(QString("%1 seleccionados  ·  %2 salidas de Tchurch activas  ·  OBS principal %3")
				      .arg(group.size())
				      .arg(manager.count())
				      .arg(obs_frontend_streaming_active() ? "activo" : "apagado"));
	};
	auto reload = [&] {
		const QSignalBlocker block(list);
		list->clear();
		auto selected = manager.selected();
		for (auto &id : manager.keys()) {
			auto *entry = new QListWidgetItem(list);
			entry->setData(Qt::UserRole, id);
			entry->setCheckState(selected.contains(id) ? Qt::Checked : Qt::Unchecked);
			entry->setSizeHint({0, 38});
		}
		if (list->count() > 0) {
			list->setCurrentRow(0);
		}
		refresh();
	};
	QObject::connect(list, &QListWidget::itemChanged, &d, [&] {
		QStringList pick;
		for (int i = 0; i < list->count(); ++i) {
			if (list->item(i)->checkState() == Qt::Checked) {
				pick << list->item(i)->data(Qt::UserRole).toString();
			}
		}
		prefs().setValue(manager.selectionKey(), pick);
		refresh();
	});
	QObject::connect(list, &QListWidget::currentRowChanged, &d, refresh);
	QObject::connect(add, &QPushButton::clicked, &d, [&] {
		if (edit(&d, {})) {
			reload();
		}
	});
	QObject::connect(editButton, &QPushButton::clicked, &d, [&] {
		auto id = selectedId();
		if (!id.isEmpty() && edit(&d, id)) {
			reload();
		}
	});
	QObject::connect(remove, &QPushButton::clicked, &d, [&] {
		auto id = selectedId();
		if (id.isEmpty() || manager.busy(id)) {
			return;
		}
		if (!confirm("Quitar destino", "Se borrará la clave guardada de " + manager.label(id) + ".",
			     "Quitar")) {
			return;
		}
		if (!setSecret("RTMP/" + id, {})) {
			QMessageBox::warning(&d, "Destinos", "No se pudo borrar la clave.");
			return;
		}
		auto ids = manager.keys();
		ids.removeAll(id);
		auto cfg = prefs();
		cfg.setValue("destinations/list", ids);
		cfg.remove("destinations/title/" + id);
		cfg.sync();
		reload();
	});
	QObject::connect(settings, &QPushButton::clicked, &d, [&] {
		d.accept();
		if (auto *a = parentWindow()->findChild<QAction *>("action_Settings")) {
			a->trigger();
		}
	});
	QObject::connect(start, &QPushButton::clicked, &d, [&] {
		launch(manager.selected());
		refresh();
	});
	QObject::connect(stop, &QPushButton::clicked, &d, [&] {
		auto id = selectedId();
		if (manager.busy(id) &&
		    confirm("Finalizar", "¿Terminar la señal de " + manager.label(id) + "?", "Detener")) {
			manager.stop(id);
		}
	});
	QObject::connect(all, &QPushButton::clicked, &d, [&] {
		if (confirm("Finalizar destinos de Tchurch",
			    "¿Terminar todas las transmisiones de Tchurch? Se conserva la grabación local y cualquier salida principal de OBS.",
			    "Finalizar salidas")) {
			for (auto &p : manager.outputs) {
				manager.stop(p.first);
			}
		}
	});
	QObject::connect(close, &QPushButton::clicked, &d, &QDialog::accept);
	QTimer watch;
	QObject::connect(&watch, &QTimer::timeout, &d, refresh);
	watch.start(750);
	reload();
	d.exec();
}
} // namespace tcwin
extern "C" bool tchurch_broadcast_prompt_saved_outputs(bool primary)
{
	const auto ids = tcwin::manager.selected();
	if (ids.isEmpty()) {
		if (primary) {
			return false;
		}
		tcwin::showOutputs();
		return true;
	}
	tcwin::launch(ids);
	return true;
}
extern "C" unsigned long tchurch_broadcast_active_outputs(void)
{
	return tcwin::manager.count();
}
extern "C" void tchurch_broadcast_set_room(const char *id)
{
	const QString name = QString::fromUtf8(id ? id : "");
	tcwin::manager.roomKey =
		name.isEmpty() ? QStringLiteral("default")
			       : QString::fromLatin1(
					 QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256).toHex());
}
namespace tcwin {
void shutdownOutputs()
{
	manager.teardown();
}
} // namespace tcwin
