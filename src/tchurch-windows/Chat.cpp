// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "Panel.hpp"
#include "Account.hpp"
#include "Messages.hpp"
#include "../tchurch-services/TchurchBroadcastServices.h"
#include <obs-frontend-api.h>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QDialog>
#include <QProcess>
#include <QScrollBar>
#include <QRadioButton>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QPointer>
#include <QDesktopServices>
#include <QSet>
#include <QUuid>
#include <QMessageBox>
#include <QDateTime>
#include <QSignalBlocker>

namespace tcwin {
namespace {
using namespace messages;
class Chat;
QPointer<Chat> chatDock;
qint64 now()
{
	return QDateTime::currentMSecsSinceEpoch();
}
constexpr auto connectionKey = "SocialStreamNinja";

class Chat final : public QDockWidget {
	QMainWindow *main;
	QProcess *channel = nullptr;
	QLabel *status, *feedback, *destination, *empty;
	QLineEdit *search, *compose;
	QCheckBox *questions, *stars;
	QPushButton *demo, *connectButton, *automatic, *replyButton, *assist, *undo, *defer, *clear;
	QComboBox *filter;
	QScrollArea *scroll;
	QVBoxLayout *feed;
	struct Tile {
		Message message;
		QFrame *frame;
		QPushButton *star, *show;
	};
	QList<Tile> items;
	QSet<QString> seen;
	QHash<QString, Message> routes;
	QSet<QString> conflicted;
	QHash<QString, qint64> lastSend;
	Message chosen, pending;
	QString onScreen, armed, answerText;
	quint64 onScreenRevision = 0, assistId = 0;
	bool connected = false, practice = false, waiting = false, exiting = false;
	int countdown = 0, unread = 0;
	QTimer timer;
	qint64 lastAuto = 0;
	void noteMessage(const QString &value)
	{
		feedback->setText(value);
		feedback->setToolTip(value);
	}
	void cancel()
	{
		timer.stop();
		pending = {};
		answerText.clear();
		countdown = 0;
		undo->hide();
	}
	void disarm()
	{
		armed.clear();
		cancel();
		automatic->setText("Respuestas IA");
		automatic->setChecked(false);
	}
	bool canSend(const Message &m) const
	{
		const auto current = routes.value(m.platform);
		return !practice && connected && channel && m.tab > 0 && current.tab == m.tab &&
		       !conflicted.contains(m.platform) && now() - current.time < 600000 && now() - m.time < 600000 &&
		       (current.event.isEmpty() || m.event.isEmpty() || current.event == m.event);
	}
	void refresh()
	{
		const bool selected = !chosen.id.isEmpty();
		const bool ready = selected && canSend(chosen);
		destination->setText(!selected ? "Selecciona Responder en un comentario."
					       : source(chosen.platform) + " · " + chosen.author +
							 (ready      ? ""
							  : practice ? " · Simulación"
								     : " · Solo lectura"));
		replyButton->setEnabled((ready || (selected && practice)) && !compose->text().trimmed().isEmpty());
		replyButton->setText(practice ? "Simular" : "Enviar");
		assist->setEnabled(!waiting && selected);
		automatic->setEnabled(practice || (connected && (ready || !armed.isEmpty())));
		clear->setVisible(!onScreen.isEmpty() && onScreenRevision == graphicRevision());
	}
	void markDisplay(const QString &id)
	{
		onScreen = id;
		onScreenRevision = graphicRevision();
		for (auto &e : items) {
			const bool visible = e.message.id == id;
			e.show->setText(visible ? "Quitar" : "Mostrar");
			e.show->setChecked(visible);
		}
		refresh();
	}
	void remove()
	{
		if (!onScreen.isEmpty() && onScreenRevision == graphicRevision()) {
			hideGraphic();
		}
		markDisplay({});
	}
	void showOnScreen(const Message &m)
	{
		if (onScreen == m.id && onScreenRevision == graphicRevision()) {
			remove();
			return;
		}
		auto name = practice ? "ENSAYO · " + m.author : m.author + " · " + source(m.platform);
		if (showMessage(name, m.value.left(480))) {
			markDisplay(m.id);
			noteMessage("Comentario en Programa.");
		} else {
			noteMessage("No se pudo mostrar. Revisa la fuente de navegador.");
		}
	}
	void applyFilter()
	{
		int matches = 0;
		const auto q = search->text().simplified();
		for (const auto &e : items) {
			const auto &m = e.message;
			const bool matchesSearch = q.isEmpty() || m.author.contains(q, Qt::CaseInsensitive) ||
						   m.value.contains(q, Qt::CaseInsensitive);
			const bool show = matchesSearch &&
					  (!filter->currentIndex() || m.platform == filter->currentData().toString()) &&
					  (!stars->isChecked() || e.star->isChecked()) &&
					  (!questions->isChecked() || question(m.value));
			e.frame->setVisible(show);
			matches += int(show);
		}
		empty->setText(items.isEmpty()
				       ? connected ? "Esperando comentarios del directo."
						   : "Usa Ensayo para practicar o Conectar para recibir comentarios."
				       : "Sin resultados con estos filtros.");
		empty->setVisible(matches == 0);
	}
	void wipe()
	{
		remove();
		disarm();
		for (auto &e : items) {
			feed->removeWidget(e.frame);
			e.frame->hide();
			e.frame->deleteLater();
		}
		items.clear();
		seen.clear();
		lastSend.clear();
		routes.clear();
		conflicted.clear();
		++assistId;
		waiting = false;
		chosen = {};
		compose->clear();
		queryReset();
		unread = 0;
		defer->hide();
		applyFilter();
		refresh();
	}
	void queryReset()
	{
		search->clear();
		questions->setChecked(false);
		stars->setChecked(false);
		filter->setCurrentIndex(0);
	}
	void choose(const Message &m)
	{
		cancel();
		chosen = m;
		++assistId;
		waiting = false;
		compose->clear();
		compose->setFocus();
		refresh();
		noteMessage(practice     ? "Ensayo local. Nada se publicará."
			    : canSend(m) ? "La respuesta va solo al origen seleccionado."
					 : "Necesitas un mensaje reciente con una pestaña identificada.");
	}
	void tile(const Message &m)
	{
		if (m.id.isEmpty() || seen.contains(m.id)) {
			return;
		}
		seen.insert(m.id);
		if (items.size() >= 160) {
			auto old = items.takeFirst();
			seen.remove(old.message.id);
			feed->removeWidget(old.frame);
			old.frame->hide();
			old.frame->deleteLater();
		}
		auto *bar = scroll->verticalScrollBar();
		const bool follow = bar->value() >= bar->maximum() - 24;
		auto *card = new QFrame;
		card->setProperty("role", "card");
		auto *layout = new QVBoxLayout(card);
		layout->setSpacing(5);
		layout->setContentsMargins(10, 6, 10, 8);
		auto *heading = ui::row(layout);
		auto *author = ui::label(heading, m.author, "normal");
		author->setToolTip(m.author);
		author->setStyleSheet("font-weight:650;");
		heading->setStretchFactor(author, 1);
		auto *favorite = ui::button(heading, "☆", {}, "quiet");
		favorite->setCheckable(true);
		favorite->setFixedWidth(24);
		favorite->setAccessibleName("Destacar comentario de " + m.author);
		connect(favorite, &QPushButton::toggled, card, [this, favorite](bool yes) {
			favorite->setText(yes ? "★" : "☆");
			applyFilter();
		});
		ui::label(layout,
			  source(m.platform) + "  ·  " + QDateTime::fromMSecsSinceEpoch(m.time).toString("hh:mm"),
			  "muted");
		auto *text = ui::label(layout, m.value, "normal");
		text->setTextInteractionFlags(Qt::TextSelectableByMouse);
		text->setStyleSheet("font-size:14px;padding-bottom:4px;");
		auto *buttons = ui::row(layout);
		auto *take = ui::button(buttons, "Mostrar", [this, m] { showOnScreen(m); });
		take->setObjectName("tcTakeMessage");
		take->setCheckable(true);
		ui::button(buttons, "Responder", [this, m] { choose(m); }, "quiet");
		feed->insertWidget(feed->count() - 1, card);
		items.append({m, card, favorite, take});
		applyFilter();
		if (follow) {
			QTimer::singleShot(0, bar, [bar] { bar->setValue(bar->maximum()); });
		} else {
			defer->setText(QString("↓ %1 nuevos").arg(++unread));
			defer->show();
		}
	}
	QString brief(const Message &m) const
	{
		const auto text = productor::referencias::normalizar(m.value);
		if (text.contains("pasaje") || text.contains("versiculo") || text.contains("cita biblica")) {
			return currentPassage().isEmpty() ? "¿Qué texto te gustaría que revisemos?"
							  : "Estamos leyendo " + currentPassage() + ".";
		}
		if (text.contains("escucha") || text.contains("audio") || text.contains("volumen")) {
			return "Gracias por avisar. ¿Cómo se escucha ahora?";
		}
		if (text.contains("de donde") || text.contains("desde donde")) {
			return "¡Gracias por acompañarnos! ¿Desde qué ciudad nos ves?";
		}
		if (text.contains("tema") || text.contains("pregunta")) {
			return "¡Gracias por tu pregunta! ¿Qué punto te gustaría que ampliemos?";
		}
		return "¿Qué opinan los demás sobre esta pregunta?";
	}
	void suggest()
	{
		if (chosen.id.isEmpty() || waiting) {
			return;
		}
		if (practice || !cloudConfigured() || !safe(chosen.value)) {
			compose->setText(brief(chosen));
			noteMessage("Sugerencia local. Revísala antes de enviar.");
			return;
		}
		waiting = true;
		refresh();
		auto request = ++assistId;
		auto original = compose->text();
		noteMessage("Preparando sugerencia privada…");
		ask(this, chosen.value, true, [this, request, original](QString value, QString error) {
			if (request != assistId) {
				return;
			}
			waiting = false;
			refresh();
			if (!error.isEmpty()) {
				noteMessage(error);
				return;
			}
			if (compose->text() != original) {
				noteMessage("Conservé tu borrador.");
				return;
			}
			compose->setText(value);
			noteMessage("Sugerencia de Terra. Revísala antes de enviar.");
		});
	}
	void sendReply(Message m, QString value, bool automaticReply)
	{
		if (value.trimmed().isEmpty()) {
			return;
		}
		if (practice && m.platform == "practice") {
			tile({QUuid::createUuid().toString(), "practice", "Tu respuesta", value, {}, 0, now(), false});
			if (!automaticReply) {
				compose->clear();
			}
			noteMessage("Simulación completada. No se publicó nada.");
			return;
		}
		if (!canSend(m) ||
		    (automaticReply && (m.platform != armed || !isVisible() || now() - m.time > 35000))) {
			noteMessage("Destino sin confirmar. Selecciona un comentario reciente.");
			return;
		}
		const auto key = m.platform + ":" + value;
		if (now() - lastSend.value(key) < 120000 || now() - lastSend.value(m.platform) < 3500) {
			noteMessage("Evité una respuesta repetida.");
			return;
		}
		const auto data = payload(m, value);
		if (data.isEmpty() || channel->state() != QProcess::Running ||
		    channel->write(data + '\n') != data.size() + 1) {
			noteMessage("Falló la entrega al conector. No se reintentará.");
			return;
		}
		lastSend[key] = now();
		lastSend[m.platform] = now();
		lastSend[m.platform + ":" + m.author] = now();
		if (lastSend.size() > 600) {
			for (auto it = lastSend.begin(); it != lastSend.end();) {
				it = now() - it.value() > 300000 ? lastSend.erase(it) : ++it;
			}
		}
		if (!automaticReply) {
			compose->clear();
		}
		noteMessage("Enviando a " + source(m.platform) + "…");
	}
	void toggleAI()
	{
		if (!armed.isEmpty()) {
			disarm();
			noteMessage("Respuestas automáticas detenidas.");
			return;
		}
		if (!practice && !canSend(chosen)) {
			disarm();
			return;
		}
		if (!practice &&
		    QMessageBox::question(
			    this, "Respuestas en " + source(chosen.platform),
			    "¿Responder a preguntas nuevas de este origen con mensajes breves locales? Verás cada borrador durante ocho segundos. Se pausa al cerrar el chat o cambiar de origen.",
			    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
			disarm();
			return;
		}
		armed = practice ? "practice" : chosen.platform;
		automatic->setText("Pausar · " + source(armed));
		automatic->setChecked(true);
		noteMessage("Preguntas nuevas · una respuesta por minuto.");
		if (practice) {
			consider({"demo", "practice", "Público", "¿Qué pasaje leemos?", {}, 0, now(), true});
		}
	}
	void consider(const Message &m)
	{
		if (!isVisible() || armed != m.platform || !m.eligible || timer.isActive() ||
		    (!practice && !canSend(m)) || now() - lastAuto < 60000 ||
		    now() - lastSend.value(m.platform + ":" + m.author) < 240000 ||
		    !compose->text().trimmed().isEmpty()) {
			return;
		}
		const auto text = brief(m);
		if (!practice && now() - lastSend.value(m.platform + ":" + text) < 120000) {
			return;
		}
		pending = m;
		answerText = text;
		countdown = 8;
		undo->setText("Cancelar · 8 s");
		undo->show();
		noteMessage(source(m.platform) + " · " + text);
		timer.start(1000);
	}
	void packet(const QByteArray &payload)
	{
		auto m = parse(payload, now());
		if (m.id.isEmpty() || seen.contains(m.id)) {
			return;
		}
		if (m.tab) {
			auto old = routes.value(m.platform);
			if (old.tab && (old.tab != m.tab ||
					(!old.event.isEmpty() && !m.event.isEmpty() && old.event != m.event))) {
				conflicted.insert(m.platform);
				disarm();
				noteMessage("Hay varias pestañas de " + source(m.platform) +
					    ". Deja abierto un solo directo y vuelve a conectar.");
			} else {
				if (m.event.isEmpty()) {
					m.event = old.event;
				}
				routes[m.platform] = m;
			}
		}
		if (now() - lastSend.value(m.platform + ":" + m.value) < 120000) {
			m.eligible = false;
			noteMessage("Respuesta vista en " + source(m.platform) + ".");
		}
		tile(m);
		refresh();
		consider(m);
	}
	void disconnectRoom()
	{
		connected = false;
		disarm();
		if (channel) {
			channel->disconnect(this);
			channel->kill();
			channel->deleteLater();
			channel = nullptr;
		}
		status->setText("Sin conexión");
		connectButton->setText("Conectar");
		demo->setEnabled(true);
		refresh();
	}
	void link()
	{
		if (channel) {
			disconnectRoom();
			wipe();
			return;
		}
		QDialog dialog(this);
		dialog.setWindowTitle("Social Stream Ninja");
		dialog.setMinimumWidth(400);
		auto *l = new QVBoxLayout(&dialog);
		ui::label(
			l,
			"1. Abre el chat del directo en el navegador con la extensión Social Stream Ninja.\n2. Activa la API y la salida de mensajes por WebSocket.\n3. Pega el enlace del panel o el identificador de la sesión.");
		auto *field = ui::input(l, "ID de sala o enlace privado de Social Stream Ninja");
		field->setEchoMode(QLineEdit::Password);
		auto saved = secret(connectionKey);
		if (!saved.isEmpty()) {
			field->setText(QString::fromUtf8(saved));
		}
		saved.fill(0);
		auto *remember = new QCheckBox("Recordar en las credenciales de este equipo");
		remember->setChecked(!field->text().isEmpty());
		l->addWidget(remember);
		auto *more = new QPushButton("Ver instrucciones de conexión");
		l->addWidget(more);
		connect(more, &QPushButton::clicked, &dialog,
			[] { QDesktopServices::openUrl(QUrl("https://socialstream.ninja/docs/commands")); });
		auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
		buttons->button(QDialogButtonBox::Ok)->setText("Conectar");
		connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
		connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
		l->addWidget(buttons);
		if (dialog.exec() != QDialog::Accepted) {
			return;
		}
		const auto roomId = messages::room(field->text());
		field->clear();
		if (roomId.isEmpty()) {
			noteMessage("Pega una sala válida de Social Stream Ninja.");
			return;
		}
		if (!setSecret(connectionKey, remember->isChecked() ? roomId.toUtf8() : QByteArray{})) {
			noteMessage("Windows no permitió actualizar las credenciales de la sala.");
			return;
		}
		practice = false;
		demo->setChecked(false);
		demo->setEnabled(false);
		wipe();
		status->setText("Conectando…");
		connectButton->setText("Desconectar");
		channel = new QProcess(this);
		auto *p = channel;
		connect(p, &QProcess::readyReadStandardOutput, this, [this, p] {
			while (p == channel && p->canReadLine()) {
				auto line = p->readLine().trimmed();
				if (line == "connected") {
					connected = true;
					status->setText("Conectado · esperando mensajes");
					refresh();
				} else if (line.startsWith("packet ") && connected) {
					packet(line.mid(7));
				} else if (line == "routed") {
					noteMessage("Entregado al conector. Esperando confirmación del chat.");
				} else if (line == "error") {
					noteMessage("Falló el envío al conector.");
				}
			}
		});
		auto closed = [this, p] {
			if (p != channel) {
				return;
			}
			disconnectRoom();
			noteMessage("Se perdió la conexión. Envíos detenidos. Vuelve a conectar.");
		};
		connect(p, &QProcess::errorOccurred, this, [closed](auto) { closed(); });
		connect(p, &QProcess::finished, this, [closed](int, QProcess::ExitStatus) { closed(); });
		p->setStandardErrorFile(QProcess::nullDevice());
		p->start(QCoreApplication::applicationDirPath() + "/ChatRelay.exe");
		p->write(roomId.toUtf8() + "\n");
	}
	void test()
	{
		if (channel) {
			return;
		}
		practice = demo->isChecked();
		wipe();
		if (!practice) {
			status->setText("Sin conexión");
			noteMessage("Ensayo cerrado.");
			return;
		}
		status->setText("Ensayo · sin conexión");
		tile({"one", "practice", "Público", "¿Qué pasaje estamos leyendo?", {}, 0, now(), true});
		tile({"two", "practice", "Público", "Se escucha muy bien. ¡Gracias!", {}, 0, now(), false});
		noteMessage("Los mensajes de ensayo son locales. Mostrar sí modifica Programa.");
	}
	static void event(obs_frontend_event type, void *raw)
	{
		auto *self = static_cast<Chat *>(raw);
		if (type == OBS_FRONTEND_EVENT_EXIT || type == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING) {
			if (type == OBS_FRONTEND_EVENT_EXIT) {
				self->exiting = true;
			}
			self->disconnectRoom();
			self->practice = false;
			self->demo->setChecked(false);
			if (!self->exiting) {
				self->wipe();
			}
		}
	}

public:
	explicit Chat(QMainWindow *w) : QDockWidget("Chat", w), main(w)
	{
		setObjectName("tcPrivateCommentsDock");
		setMinimumWidth(280);
		setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
		auto *panel = new QWidget;
		auto *l = ui::body(panel, 10);
		setWidget(panel);
		ui::titleless(this);
		ui::header(l, this, "Chat");
		auto *r = ui::row(l);
		connectButton = ui::button(r, "Conectar", [this] { link(); }, "primary");
		demo = ui::button(r, "Ensayo", [this] { test(); });
		demo->setCheckable(true);
		demo->setObjectName("tcChatDemo");
		ui::button(r, "Invitados", [] { tchurch_broadcast_open_service("guests"); }, "quiet");
		status = ui::label(l, "Sin conexión", "notice");
		search = ui::input(l, "Buscar autor o comentario…");
		r = ui::row(l);
		filter = new QComboBox;
		filter->addItem("Todos", "");
		filter->addItem("YouTube", "youtube");
		filter->addItem("Facebook", "facebook");
		r->addWidget(filter, 1);
		questions = new QCheckBox("Preguntas");
		r->addWidget(questions);
		stars = new QCheckBox("★");
		stars->setAccessibleName("Destacados");
		r->addWidget(stars);
		scroll = ui::sheet(feed);
		l->addWidget(scroll, 5);
		empty = ui::label(feed, "");
		feed->addStretch();
		connect(search, &QLineEdit::textChanged, this, [this] { applyFilter(); });
		connect(filter, &QComboBox::currentIndexChanged, this, [this] { applyFilter(); });
		for (auto *box : {questions, stars}) {
			connect(box, &QCheckBox::toggled, this, [this] { applyFilter(); });
		}
		defer = ui::button(l, "Ver nuevos", [this] {
			auto *b = scroll->verticalScrollBar();
			b->setValue(b->maximum());
			unread = 0;
			defer->hide();
		});
		defer->hide();
		clear = ui::button(l, "Quitar comentario de Programa", [this] { remove(); }, "warn");
		clear->hide();
		destination = ui::label(l, "");
		compose = ui::input(l, "Escribe una respuesta breve…", 180);
		r = ui::row(l);
		assist = ui::button(r, "Sugerir", [this] { suggest(); });
		automatic = ui::button(r, "Respuestas IA", [this] { toggleAI(); });
		automatic->setCheckable(true);
		replyButton = ui::button(
			r, "Enviar",
			[this] {
				cancel();
				sendReply(chosen, compose->text().simplified(), false);
			},
			"primary");
		feedback = ui::label(l, "Los envíos automáticos están apagados.");
		undo = ui::button(
			l, "Cancelar",
			[this] {
				cancel();
				noteMessage("Envío cancelado.");
			},
			"warn");
		undo->hide();
		connect(compose, &QLineEdit::textChanged, this, [this] {
			if (timer.isActive()) {
				cancel();
			}
			refresh();
		});
		connect(this, &QDockWidget::visibilityChanged, this, [this](bool visible) {
			if (!visible && !armed.isEmpty()) {
				disarm();
				noteMessage("Respuestas automáticas en pausa.");
			}
		});
		connect(&timer, &QTimer::timeout, this, [this] {
			if (--countdown > 0) {
				undo->setText(QString("Cancelar · %1 s").arg(countdown));
				return;
			}
			const auto m = pending;
			const auto text = answerText;
			cancel();
			lastAuto = now();
			sendReply(m, text, true);
		});
		auto *sync = new QTimer(this);
		sync->setInterval(1000);
		connect(sync, &QTimer::timeout, this, [this] {
			if (!isVisible() || exiting) {
				return;
			}
			if (!onScreen.isEmpty() && onScreenRevision != graphicRevision()) {
				markDisplay({});
			}
			refresh();
		});
		sync->start();
		obs_frontend_add_event_callback(event, this);
		applyFilter();
		refresh();
	}
	~Chat() override
	{
		if (!exiting && obs_initialized()) {
			obs_frontend_remove_event_callback(event, this);
		}
		if (channel) {
			channel->disconnect(this);
			channel->kill();
		}
	}
	void reveal() { ui::showDock(main, this, 342); }
};
} // namespace
void openChat(QMainWindow *main)
{
	if (!chatDock) {
		chatDock = new Chat(main);
	}
	chatDock->reveal();
}
} // namespace tcwin
