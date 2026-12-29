// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "Panel.hpp"
#include "Account.hpp"
#include "Voice.hpp"
#include "../productor/Direccion.hpp"
#include "../widgets/TchurchPersonalMusic.hpp"
#include "../tchurch-services/TchurchBroadcastServices.h"
#include <obs-frontend-api.h>
#include <QTimer>
#include <QTabWidget>
#include <QPointer>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QSpinBox>
#include <QToolButton>
#include <QFileInfo>
#include <QColorDialog>
#include <QUrlQuery>
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonDocument>
#include <QCheckBox>
#include <QShortcut>
#include <QSplitter>
#include <QGridLayout>
#include <algorithm>

namespace tcwin {
namespace {
using Music = tchurch::PersonalMusic;
class Producer;
QPointer<Producer> desk;
QUrl display(const QString &kind, const QString &title, const QString &body = {}, int seconds = 8, bool sticky = false,
	     const QString &color = "#c7b7ff")
{
	QUrl url = QUrl::fromLocalFile(resource("stage.html"));
	QUrlQuery query;
	query.addQueryItem("kind", kind);
	query.addQueryItem("title", title);
	query.addQueryItem("body", body);
	query.addQueryItem("seconds", QString::number(seconds));
	query.addQueryItem("sticky", sticky ? "1" : "0");
	query.addQueryItem("color", color);
	url.setQuery(query);
	return url;
}

class Producer final : public QObject {
	QMainWindow *main;
	QDockWidget *dock;
	QPushButton *toggle, *listen, *config;
	QTabWidget *tabs;
	QLineEdit *command, *reference, *headline, *subhead;
	QPlainTextEdit *answer;
	QComboBox *mode, *format, *list;
	QSpinBox *seconds;
	QCheckBox *pin;
	Voice voice;
	QLabel *status, *mic, *transcript, *passage, *account;
	productor::Pasaje bible;
	QElapsedTimer lastTime;
	QString lastPhrase, accent = "#c7b7ff";
	QUrl lastVisual;
	bool waiting = false, closing = false;
	quint64 answerId = 0;
	QStringList pages;
	int currentPage = 0;

	void say(const QString &msg)
	{
		status->setText(msg);
		status->setToolTip(msg);
		note(msg);
	}
	void show(const QUrl &url, const QString &label)
	{
		if (closing) {
			return;
		}
		if (!graphic(url)) {
			say("Comprueba el módulo de navegador del estudio.");
			return;
		}
		lastVisual = url;
		say(label);
	}
	void clean()
	{
		hideGraphic();
		say("Gráfico retirado.");
	}
	void page(int n)
	{
		if (n < 0 || n >= pages.size()) {
			return;
		}
		currentPage = n;
		auto title = bible.ref;
		if (pages.size() > 1) {
			title += QString("   ·   %1 / %2").arg(n + 1).arg(pages.size());
		}
		show(display("bible", title, pages[n], 0, true, accent), title + " en Programa");
	}
	void text(const productor::Pasaje &v, bool take = true)
	{
		if (v.texto.isEmpty()) {
			say(v.error.isEmpty() ? QStringLiteral("Escribe el libro, capítulo y versículo.") : v.error);
			return;
		}
		bible = v;
		pages.clear();
		QString block;
		for (const auto &line : v.texto.split('\n')) {
			if (!block.isEmpty() && block.size() + line.size() > 410) {
				pages << block;
				block.clear();
			}
			for (const auto &word : line.split(' ', Qt::SkipEmptyParts)) {
				if (block.size() + word.size() > 520) {
					pages << block;
					block.clear();
				}
				if (!block.isEmpty()) {
					block += ' ';
				}
				block += word;
			}
		}
		if (!block.isEmpty()) {
			pages << block;
		}
		currentPage = 0;
		reference->setText(v.ref.section(" · ", 0, 0));
		passage->setText(v.ref + "\n\n" + v.texto);
		if (take) {
			page(0);
		} else {
			say("Pasaje preparado.");
		}
	}
	void nextVerse(const QString &step)
	{
		if (step == "+1" && currentPage + 1 < pages.size()) {
			return page(currentPage + 1);
		}
		if (step == "-1" && currentPage > 0) {
			return page(currentPage - 1);
		}
		text(productor::navegarPasaje(bible.ref, step, "RV1909"));
	}
	void effect(const QString &id)
	{
		if (id == "entrada") {
			return show(display("intro", subhead->text(),
					    headline->text().isEmpty() ? "Bienvenidos" : headline->text(),
					    seconds->value(), false, accent),
				    "Entrada en Programa.");
		}
		if (id == "robot") {
			return show(display("robot", "¡Hola a todos!", {}, 6, false, accent), "Saludo en Programa.");
		}
		if (id == "cuenta") {
			return show(display("count", "Comenzamos en", {}, seconds->value(), false, accent),
				    "Cuenta regresiva en Programa.");
		}
		show(display(id, {}, {}, seconds->value()), "Animación en Programa.");
	}
	void custom()
	{
		if (headline->text().trimmed().isEmpty()) {
			say("Escribe un título para el gráfico.");
			return;
		}
		show(display(format->currentData().toString(), subhead->text(), headline->text(), seconds->value(),
			     pin->isChecked(), accent),
		     "Título en Programa.");
	}
	void create(QString brief)
	{
		QString clean = brief.trimmed();
		if (clean.isEmpty()) {
			open(2);
			return;
		}
		auto norm = productor::referencias::normalizar(clean);
		if (norm.contains("fuego") || norm.contains("rojo")) {
			accent = "#ff996f";
		} else if (norm.contains("dorado") || norm.contains("oro")) {
			accent = "#ffd486";
		} else if (norm.contains("azul")) {
			accent = "#80bdff";
		} else if (norm.contains("verde")) {
			accent = "#8ce2ba";
		}
		format->setCurrentIndex(norm.contains("pantalla completa") || norm.contains("entrada") ? 1 : 0);
		QRegularExpression title(
			R"((?:que diga|con el texto|con la frase|con el título|con el titulo)\s+(.+)$)",
			QRegularExpression::CaseInsensitiveOption);
		auto match = title.match(clean);
		headline->setText((match.hasMatch() ? match.captured(1) : clean).left(110));
		subhead->clear();
		open(2);
		say("Gráfico preparado. Pulsa Mostrar o di «lanza la animación».");
	}
	void presets()
	{
		const QSignalBlocker block(list);
		list->clear();
		list->addItem("Mis rótulos");
		for (auto name : prefs().value("graphics/names").toStringList()) {
			list->addItem(name);
		}
	}
	void save()
	{
		auto name = headline->text().simplified();
		if (name.isEmpty()) {
			say("Falta el título.");
			return;
		}
		auto store = prefs();
		auto names = store.value("graphics/names").toStringList();
		name = name.left(70);
		names.removeAll(name);
		names.prepend(name);
		store.setValue("graphics/names", names.mid(0, 80));
		const QJsonObject value{{"title", headline->text()}, {"rubric", subhead->text()},
					{"accent", accent},          {"seconds", seconds->value()},
					{"pin", pin->isChecked()},   {"format", format->currentIndex()}};
		store.setValue("graphics/items/" + name.toUtf8().toHex(),
			       QJsonDocument(value).toJson(QJsonDocument::Compact));
		store.sync();
		presets();
		say("Rótulo guardado en este equipo.");
	}
	void load(int i)
	{
		if (i <= 0) {
			return;
		}
		auto name = list->itemText(i);
		auto obj =
			QJsonDocument::fromJson(prefs().value("graphics/items/" + name.toUtf8().toHex()).toByteArray())
				.object();
		if (obj.isEmpty()) {
			return;
		}
		headline->setText(obj["title"].toString());
		subhead->setText(obj["rubric"].toString());
		accent = obj["accent"].toString();
		seconds->setValue(obj["seconds"].toInt());
		pin->setChecked(obj["pin"].toBool());
		format->setCurrentIndex(obj["format"].toInt());
		say("Rótulo preparado.");
	}
	void previous()
	{
		if (!lastVisual.isEmpty()) {
			show(lastVisual, "Gráfico repetido.");
		} else {
			say("Todavía no hay un gráfico.");
		}
	}
	void editorial(QString input)
	{
		if (waiting) {
			say("Hay una consulta en curso.");
			return;
		}
		if (!cloudConfigured()) {
			open(3);
			say("Configura tu propia clave de OpenAI para las consultas.");
			return;
		}
		waiting = true;
		quint64 request = ++answerId;
		say("Consultando a Terra Max… Puedes seguir cambiando de plano.");
		ask(this, input, false, [this, request](QString value, QString error) {
			if (closing || answerId != request) {
				return;
			}
			waiting = false;
			if (!error.isEmpty()) {
				say(error);
				return;
			}
			tabs->setCurrentIndex(0);
			answer->setPlainText(value);
			answer->show();
			say("Respuesta privada. No está en Programa.");
		});
	}
	void moveVideo(const QString &id, const QString &arg)
	{
		auto source = playback();
		if (!source) {
			say("Elige un video de la fila inferior.");
			return;
		}
		if (id == "reiniciar") {
			obs_source_media_restart(source);
		} else if (id == "salto" || id == "posicion") {
			int64_t target =
				1000LL * arg.toLongLong() + (id == "salto" ? obs_source_media_get_time(source) : 0LL);
			obs_source_media_set_time(
				source,
				std::clamp<int64_t>(target, 0,
						    std::max<int64_t>(0, obs_source_media_get_duration(source) - 1)));
		} else {
			obs_source_media_play_pause(source, id == "pausa");
		}
		say(id == "pausa"    ? "Video en pausa."
		    : id == "seguir" ? "Reproduciendo video."
				     : "Posición actualizada.");
	}
	bool named(const QString &value)
	{
		const auto normalized = productor::referencias::normalizar(value);
		const auto found =
			QRegularExpression("^(?:pon|muestra|cambia a|abre) (?:la )?escena (.+)$").match(normalized);
		if (!found.hasMatch()) {
			return false;
		}
		obs_frontend_source_list sources{};
		obs_frontend_get_scenes(&sources);
		OBSSource match;
		for (size_t i = 0; i < sources.sources.num; ++i) {
			auto *s = sources.sources.array[i];
			if (productor::referencias::normalizar(QString::fromUtf8(obs_source_get_name(s))) ==
			    found.captured(1)) {
				if (match) {
					match = nullptr;
					break;
				}
				match = s;
			}
		}
		obs_frontend_source_list_free(&sources);
		if (!match) {
			say("Revisa el nombre de la escena.");
			return true;
		}
		returnToCamera();
		obs_frontend_set_current_scene(match);
		say("Escena · " + QString::fromUtf8(obs_source_get_name(match)));
		return true;
	}
	void solo()
	{
		returnToCamera();
		for (auto *b : main->findChildren<QToolButton *>("tcLayout")) {
			if (b->accessibleName() == "Solo") {
				b->click();
				break;
			}
		}
		say("Plano del conductor.");
	}
	void run(const QString &id, const QString &arg = {}, const QString &full = {})
	{
		if (id == "cita") {
			return text(full.isEmpty() ? productor::buscar(arg) : productor::Pasaje{arg, full, {}});
		}
		if (id == "verso") {
			return nextVerse(arg);
		}
		if (id == "mostrarCita") {
			return text(productor::buscar(reference->text()));
		}
		if (id == "solo") {
			return solo();
		}
		if (id == "reaccion" || id == "video") {
			if (!takeLayout(id == "reaccion")) {
				say("Selecciona un recurso en la fila inferior.");
			}
			return;
		}
		if (QStringList{"seguir", "pausa", "reiniciar", "salto", "posicion"}.contains(id)) {
			return moveVideo(id, arg);
		}
		if (QStringList{"entrada", "fuego", "confeti", "cuenta", "ondas", "robot"}.contains(id)) {
			return effect(id);
		}
		if (id == "quitar") {
			return clean();
		}
		if (id == "repetir") {
			return previous();
		}
		if (id == "marca") {
			markClip();
			return;
		}
		if (id == "guardar") {
			return save();
		}
		if (id == "crear") {
			return create(arg);
		}
		if (id == "lanzar") {
			return custom();
		}
		if (id == "desactivar" || id == "cortar" || id == "detener") {
			voice.stop();
			if (id == "detener") {
				clean();
				returnToCamera();
				if (Music::status().playing) {
					Music::toggle();
				}
			}
			return;
		}
		if (id == "musica" || id == "silencio" || id == "subir" || id == "bajar") {
			auto music = Music::status();
			if (!music.available) {
				say("Añade un audio a Música.");
				return;
			}
			if (id == "subir" || id == "bajar") {
				music = Music::adjustVolume(id == "subir" ? 1 : -1);
			} else if (music.playing != (id == "musica")) {
				music = Music::toggle();
			}
			say(QString("Música %1 · %2 dB").arg(music.playing ? "activa" : "en pausa").arg(music.volumeDb));
			return;
		}
		say("Prueba «pon fuego», «solo cámara» o una referencia bíblica.");
	}
	void typed()
	{
		auto value = command->text().simplified();
		if (value.isEmpty()) {
			return;
		}
		command->clear();
		const auto plain = productor::sinInvocacion(value);
		if (named(plain)) {
			return;
		}
		const auto exact = productor::interpretar(plain);
		if (exact.accion == "pregunta" || productor::peticionEditorial(plain)) {
			return editorial(plain);
		}
		if (!exact.accion.isEmpty()) {
			return run(exact.accion, exact.argumento);
		}
		const auto action = productor::decidir(value);
		if (!action.accion.isEmpty()) {
			return run(action.accion, action.titulo, action.texto);
		}
		return run({});
	}
	void heard(const QString &value, bool finalResult)
	{
		transcript->setText(value.left(164));
		transcript->setToolTip(value);
		if (!finalResult || closing || !voice.active()) {
			return;
		}
		if (lastTime.isValid() && lastTime.elapsed() < 2400 && lastPhrase == value) {
			return;
		}
		lastPhrase = value;
		lastTime.restart();
		const auto action = productor::decidir(value);
		if (action.accion == "desactivar") {
			voice.stop();
			return;
		}
		const bool direct = productor::invocaProductor(value);
		if (!direct && mode->currentIndex() == 0) {
			return;
		}
		if (direct && named(productor::sinInvocacion(value))) {
			return;
		}
		if (!action.accion.isEmpty()) {
			run(action.accion, action.titulo, action.texto);
		} else if (direct) {
			const auto exact = productor::interpretar(productor::sinInvocacion(value));
			if (exact.accion != "pregunta") {
				run(exact.accion, exact.argumento);
			}
		}
	}
	void accountLabel()
	{
		account->setText(cloudConfigured() ? "Clave guardada · GPT-6.1 Terra Max"
						   : "Sin clave · controles locales disponibles");
	}
	void build()
	{
		dock = new QDockWidget("Productor IA", main);
		dock->setObjectName("tcProducerDock");
		dock->setMinimumWidth(307);
		dock->setAllowedAreas(Qt::RightDockWidgetArea | Qt::LeftDockWidgetArea);
		auto *panel = new QWidget;
		auto *body = ui::body(panel);
		dock->setWidget(panel);
		ui::titleless(dock);
		ui::header(body, dock, "Productor IA");
		auto *r = ui::row(body);
		listen = ui::button(
			r, "Escuchar",
			[this] {
				if (voice.active()) {
					voice.stop();
				} else {
					voice.listen();
				}
			},
			"primary");
		listen->setObjectName("tcListen");
		mode = new QComboBox;
		mode->addItems({"Solo órdenes", "Automático"});
		mode->setAccessibleName("Modo de dirección");
		r->addWidget(mode, 1);
		mic = ui::label(body, "Micrófono del conductor · local");
		transcript = ui::label(body, "Di «Productor, pon fuego»", "normal");
		r = ui::row(body);
		command = ui::input(r, "Orden, cita o pregunta…", 1000);
		command->setObjectName("tcCommand");
		ui::button(r, "Ir", [this] { typed(); }, "primary")->setFixedWidth(40);
		connect(command, &QLineEdit::returnPressed, this, [this] { typed(); });
		status = ui::label(body, "Listo para ensayar.", "notice");
		status->setObjectName("tcProducerStatus");
		tabs = new QTabWidget;
		tabs->setUsesScrollButtons(false);
		body->addWidget(tabs, 1);
		QVBoxLayout *l;
		tabs->addTab(ui::sheet(l), "Estudio");
		ui::label(l, "PLANO", "label");
		r = ui::row(l);
		ui::button(r, "Solo", [this] { solo(); });
		ui::button(r, "Con cámara", [this] { run("reaccion"); });
		ui::button(r, "Completo", [this] { run("video"); });
		r = ui::row(l);
		ui::button(r, "Pausar", [this] { run("pausa"); });
		ui::button(r, "Seguir", [this] { run("seguir"); });
		ui::button(r, "Marcar clip", [] { markClip(); });
		ui::label(l, "ANIMACIONES", "label");
		r = ui::row(l);
		ui::button(r, "Entrada", [this] { effect("entrada"); });
		ui::button(r, "Cuenta", [this] { effect("cuenta"); });
		ui::button(r, "Saludo", [this] { effect("robot"); });
		r = ui::row(l);
		ui::button(r, "Confeti", [this] { effect("confeti"); });
		ui::button(r, "Fuego", [this] { effect("fuego"); });
		ui::button(r, "Ondas", [this] { effect("ondas"); });
		ui::button(l, "Abrir chat del público", [] { tchurch_broadcast_open_service("chat"); }, "quiet");
		answer = new QPlainTextEdit;
		answer->setReadOnly(true);
		answer->setMinimumHeight(130);
		answer->hide();
		l->addWidget(answer);
		ui::label(l,
			  "Al soltar archivos, las imágenes y videos quedan abajo. Los audios se guardan en Música.");
		l->addStretch();
		tabs->addTab(ui::sheet(l), "Biblia");
		ui::label(l, "REINA-VALERA 1909", "label");
		reference = ui::input(l, "Juan 3:16 o Salmo 23:1-3");
		reference->setObjectName("tcReference");
		auto take = [this] {
			text(productor::buscar(reference->text()));
		};
		connect(reference, &QLineEdit::returnPressed, this, take);
		ui::button(l, "Mostrar en Programa", take, "primary");
		r = ui::row(l);
		ui::button(r, "‹ Anterior", [this] { nextVerse("-1"); });
		ui::button(r, "Siguiente ›", [this] { nextVerse("+1"); });
		passage = ui::label(l, "Escribe un pasaje o di «Productor, muestra Juan tres dieciséis».", "normal");
		passage->setTextInteractionFlags(Qt::TextSelectableByMouse);
		l->addStretch();
		tabs->addTab(ui::sheet(l), "Gráficos");
		list = new QComboBox;
		list->setAccessibleName("Rótulos guardados");
		l->addWidget(list);
		presets();
		connect(list, &QComboBox::activated, this, [this](int i) { load(i); });
		headline = ui::input(l, "Título principal", 110);
		subhead = ui::input(l, "Nombre o subtítulo", 75);
		format = new QComboBox;
		format->addItem("Rótulo inferior", "title");
		format->addItem("Pantalla completa", "center");
		l->addWidget(format);
		r = ui::row(l);
		ui::button(r, "Color", [this] {
			auto c = QColorDialog::getColor(QColor(accent), dock, "Color de acento");
			if (c.isValid()) {
				accent = c.name();
			}
		});
		seconds = new QSpinBox;
		seconds->setRange(1, 3600);
		seconds->setValue(8);
		seconds->setSuffix(" s");
		seconds->setAccessibleName("Duración de las animaciones");
		r->addWidget(seconds);
		pin = new QCheckBox("Mantener");
		pin->setChecked(true);
		r->addWidget(pin);
		r = ui::row(l);
		ui::button(r, "Guardar", [this] { save(); });
		ui::button(r, "Mostrar", [this] { custom(); }, "primary");
		l->addStretch();
		tabs->addTab(ui::sheet(l), "Ajustes");
		ui::label(l, "VOZ Y DIRECCIÓN", "label");
		ui::label(
			l,
			"Solo órdenes espera la palabra «Productor». Automático detecta indicaciones de cámara, animaciones y citas durante la conversación. El reconocimiento se realiza en este equipo.");
		ui::label(
			l,
			"Silenciar el micrófono detiene la escucha. La voz nunca inicia emisiones ni publica mensajes.");
		ui::label(l, "CONSULTAS PRIVADAS", "label");
		account = ui::label(l, {});
		accountLabel();
		config = ui::button(l, "Configurar OpenAI…", [this] {
			cloudSettings(dock);
			accountLabel();
		});
		ui::label(l, "Solo al escribir una pregunta o pedir una sugerencia. La API puede tener costo.");
		l->addStretch();
		ui::button(body, "Quitar gráfico", [this] { clean(); }, "warn")->setObjectName("tcRemoveGraphic");
		dock->hide();
		auto *head = main->findChild<QWidget *>("tcStageHeader");
		auto *top = head ? qobject_cast<QHBoxLayout *>(head->layout()) : nullptr;
		if (!top) {
			return;
		}
		toggle = new QPushButton("Productor IA", head);
		toggle->setObjectName("tcProducer");
		toggle->setAccessibleName("Productor IA");
		toggle->setCheckable(true);
		toggle->setStyleSheet(
			"QPushButton#tcProducer{background:#504091;color:white;padding:6px 8px;border:1px solid #a697ee;font-weight:600;border-radius:6px;}QPushButton#tcProducer:checked{background:#6c56bf;}QPushButton#tcProducer[hearing=\"true\"]{background:#166456;}");
		top->insertWidget(top->indexOf(head->findChild<QPushButton *>("tcDestinations")), toggle);
		connect(toggle, &QPushButton::clicked, this, [this](bool checked) {
			if (checked) {
				open(-1);
			} else {
				dock->hide();
			}
		});
		connect(dock, &QDockWidget::visibilityChanged, this, [this](bool on) { toggle->setChecked(on); });
		voice.state = [this](const QString &message) {
			if (closing) {
				return;
			}
			mic->setText(message);
			listen->setText(voice.active() ? "Detener" : "Escuchar");
			toggle->setProperty("hearing", voice.active());
			toggle->setText(voice.active() ? "● Escuchando" : "Productor IA");
			toggle->style()->unpolish(toggle);
			toggle->style()->polish(toggle);
			if (!voice.active()) {
				transcript->setText("Di «Productor, pon fuego»");
			}
		};
		voice.heard = [this](QString value, bool done) {
			heard(value, done);
		};
		connect(mode, &QComboBox::currentIndexChanged, this, [this](int n) {
			say(n ? "Automático · reconoce frases de producción." : "Empieza cada orden con «Productor».");
		});
	}
	static void event(obs_frontend_event evt, void *user)
	{
		auto *self = static_cast<Producer *>(user);
		if (evt == OBS_FRONTEND_EVENT_EXIT || evt == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING) {
			if (evt == OBS_FRONTEND_EVENT_EXIT) {
				self->closing = true;
			}
			self->voice.stop();
			self->waiting = false;
			++self->answerId;
			if (!self->closing) {
				self->answer->clear();
				self->answer->hide();
			}
		}
	}

public:
	explicit Producer(QMainWindow *w) : QObject(w), main(w), voice(nullptr)
	{
		build();
		obs_frontend_add_event_callback(event, this);
	}
	~Producer() override
	{
		if (!closing && obs_initialized()) {
			obs_frontend_remove_event_callback(event, this);
		}
	}
	void open(int tab)
	{
		if (tab >= 0) {
			tabs->setCurrentIndex(tab);
		}
		ui::showDock(main, dock);
		if (tab < 0 || tab == 0) {
			command->setFocus();
		}
	}
};
} // namespace
void installProducer(QMainWindow *w)
{
	if (!desk) {
		desk = new Producer(w);
	}
}
void openProducer(int index)
{
	if (desk) {
		desk->open(index);
	}
}
bool showMessage(const QString &name, const QString &body, int seconds)
{
	return graphic(display("chat", name.left(80), body.left(480), seconds, seconds == 0));
}
} // namespace tcwin
