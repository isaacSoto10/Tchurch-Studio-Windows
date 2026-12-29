// SPDX-License-Identifier: GPL-2.0-or-later
#include "Home.hpp"
#include <obs.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QCoreApplication>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#include <QThread>
#include <QUuid>
#include <QVBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QSet>
#include <algorithm>
#include <functional>
extern "C" void tchurch_broadcast_open_service(const char *);
extern "C" void tchurch_broadcast_set_room(const char *);
extern "C" unsigned long tchurch_broadcast_active_outputs(void);

namespace {
QString storePath()
{
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
			    "/Tchurch Studio Broadcast/production";
	QDir().mkpath(dir);
	return dir + "/studios.json";
}
QString currentCollection()
{
	char *name = obs_frontend_get_current_scene_collection();
	QString value = QString::fromUtf8(name ? name : "");
	bfree(name);
	return value;
}
QStringList collections()
{
	QStringList result;
	char **names = obs_frontend_get_scene_collections();
	if (names) {
		for (char **s = names; *s; ++s) {
			result.append(QString::fromUtf8(*s));
		}
	}
	bfree(names);
	return result;
}
bool outputActive()
{
	return obs_frontend_streaming_active() || obs_frontend_recording_active() ||
	       obs_frontend_replay_buffer_active() || tchurch_broadcast_active_outputs() > 0;
}
QString displayTime(const QString &iso)
{
	return QDateTime::fromString(iso, Qt::ISODate).toLocalTime().toString("dd/MM/yyyy · HH:mm");
}

enum class HomeIcon { Live, Record, Webinar, Calendar, Destinations, Members, Clips, Studio, File, Plus, Arrow };

QIcon homeIcon(HomeIcon icon, const QColor &color = QColor("#62519e"))
{
	QPixmap pixmap(48, 48);
	pixmap.setDevicePixelRatio(2);
	pixmap.fill(Qt::transparent);
	QPainter p(&pixmap);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QPen(color, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	auto rect = [&](float x, float y, float w, float h) { p.drawRoundedRect(QRectF(x, y, w, h), 2, 2); };
	auto line = [&](float x, float y, float a, float b) { p.drawLine(QPointF(x, y), QPointF(a, b)); };
	const auto circle = [&](float x, float y, float r) { p.drawEllipse(QPointF(x, y), r, r); };
	switch (icon) {
	case HomeIcon::Live:
		rect(3, 6, 12, 12);
		line(15, 10, 21, 7);
		line(21, 7, 21, 17);
		line(21, 17, 15, 14);
		break;
	case HomeIcon::Record:
		circle(12, 12, 8);
		p.setBrush(color);
		circle(12, 12, 3.3f);
		break;
	case HomeIcon::Webinar:
		rect(3, 4, 18, 13);
		line(12, 17, 12, 21);
		line(8, 21, 16, 21);
		circle(12, 9, 1.8f);
		p.drawArc(QRectF(8, 11, 8, 5), 0, 180 * 16);
		break;
	case HomeIcon::Calendar:
		rect(3, 5, 18, 16);
		line(7, 3, 7, 7);
		line(17, 3, 17, 7);
		line(3, 10, 21, 10);
		break;
	case HomeIcon::Destinations:
		rect(4, 4, 6, 6);
		rect(14, 14, 6, 6);
		line(7, 10, 7, 17);
		line(7, 17, 14, 17);
		break;
	case HomeIcon::Members:
		circle(9, 8, 3);
		p.drawArc(QRectF(3, 13, 12, 10), 0, 180 * 16);
		p.drawArc(QRectF(15, 5, 5, 6), -90 * 16, 180 * 16);
		p.drawArc(QRectF(14, 13, 7, 10), 0, 80 * 16);
		break;
	case HomeIcon::Clips:
		circle(6, 7, 3);
		circle(6, 17, 3);
		line(8, 9, 20, 18);
		line(8, 15, 20, 6);
		break;
	case HomeIcon::Studio:
		rect(3, 4, 18, 16);
		line(3, 8, 21, 8);
		line(10, 8, 10, 20);
		break;
	case HomeIcon::File:
		rect(3, 5, 18, 14);
		line(10, 9, 15, 12);
		line(15, 12, 10, 15);
		line(10, 15, 10, 9);
		break;
	case HomeIcon::Plus:
		line(12, 5, 12, 19);
		line(5, 12, 19, 12);
		break;
	case HomeIcon::Arrow:
		line(4, 12, 19, 12);
		line(14, 7, 19, 12);
		line(14, 17, 19, 12);
		break;
	}
	p.end();
	return QIcon(pixmap);
}

class HomeTitle final : public QLabel {
	QString title;
	void fit()
	{
		const auto visible = fontMetrics().elidedText(title, Qt::ElideRight, width());
		setText(visible);
		setToolTip(visible == title ? QString{} : title.toHtmlEscaped());
	}
	void resizeEvent(QResizeEvent *event) override
	{
		QLabel::resizeEvent(event);
		fit();
	}

public:
	explicit HomeTitle(const QString &text)
	{
		setTextFormat(Qt::PlainText);
		setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		setTitle(text);
	}
	void setTitle(const QString &text)
	{
		title = text;
		setAccessibleName(text);
		fit();
	}
};

class HomeAction final : public QFrame {
	QPushButton *hitTarget;
	void resizeEvent(QResizeEvent *event) override
	{
		QFrame::resizeEvent(event);
		hitTarget->setGeometry(rect());
		hitTarget->raise();
	}

public:
	HomeAction(const QString &title, const QString &description, bool primary)
		: hitTarget(new QPushButton(this))
	{
		setObjectName(primary ? "homeCreatePrimary" : "homeCreate");
		setFixedHeight(66);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		hitTarget->setObjectName(primary ? "createLive" : "homeCreateHit");
		hitTarget->setAccessibleName(title);
		hitTarget->setAccessibleDescription(description);
		hitTarget->setAutoDefault(false);
		hitTarget->setFocusPolicy(Qt::StrongFocus);
		hitTarget->setCursor(Qt::PointingHandCursor);
		hitTarget->setGeometry(rect());
	}
	QPushButton *button() const { return hitTarget; }
};

class Home final : public QDialog {
	QJsonObject data;
	QTabBar *tabs = nullptr;
	QLabel *status = nullptr;
	QLabel *outputBadge = nullptr;
	QLabel *studioLabel = nullptr;
	HomeTitle *studioTitle = nullptr;
	QLineEdit *search = nullptr;
	QScrollArea *libraryScroll = nullptr;
	QVBoxLayout *libraryRows = nullptr;
	QPushButton *newStudio = nullptr;
	int displayedTab = -1;
	bool valid = true;
	QString sessionAtStart;
	QString lastRecording;
	QString multipleRoom;
	bool multipleActive = false;
	static QPushButton *button(const QString &text, QWidget *parent = nullptr)
	{
		auto *b = new QPushButton(text, parent);
		b->setMinimumHeight(34);
		b->setAutoDefault(false);
		b->setCursor(Qt::PointingHandCursor);
		return b;
	}
	void notice(const QString &message)
	{
		status->setText(message);
		status->setVisible(!message.isEmpty());
	}
	void updateOutputBadge()
	{
		const bool live = obs_frontend_streaming_active();
		const bool recording = obs_frontend_recording_active();
		const bool otherOutput = obs_frontend_replay_buffer_active() || tchurch_broadcast_active_outputs() > 0;
		const bool active = live || recording || otherOutput;
		QStringList states;
		if (live) {
			states << "En vivo";
		} else if (otherOutput) {
			states << "Salida activa";
		}
		if (recording) {
			states << "Grabando";
		}
		outputBadge->setText(active ? states.join(" · ") : QString("Fuera del aire"));
		if (outputBadge->property("active").toBool() != active) {
			outputBadge->setProperty("active", active);
			outputBadge->style()->unpolish(outputBadge);
			outputBadge->style()->polish(outputBadge);
		}
	}
	void updateCurrentStudio()
	{
		const auto title = roomFor(currentCollection())["title"].toString();
		studioLabel->setText(title.isEmpty() ? "Editor de transmisión" : "Estudio abierto");
		studioTitle->setTitle(title.isEmpty() ? "El editor está listo" : title);
	}
	void showEditor()
	{
		hide();
		if (auto *main = static_cast<QWidget *>(obs_frontend_get_main_window())) {
			main->show();
			main->raise();
			main->activateWindow();
		}
	}
	bool save()
	{
		if (!valid) {
			return false;
		}
		QSaveFile file(storePath());
		const QByteArray bytes = QJsonDocument(data).toJson();
		if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit()) {
			return true;
		}
		notice("No se pudo guardar la biblioteca en este equipo.");
		return false;
	}
	void mutateRooms(const QString &id, const std::function<void(QJsonObject &)> &op)
	{
		auto list = data["rooms"].toArray();
		for (qsizetype i = 0; i < list.size(); ++i) {
			auto obj = list[i].toObject();
			if (obj["id"].toString() != id) {
				continue;
			}
			op(obj);
			list[i] = obj;
			data["rooms"] = list;
			save();
			break;
		}
	}
	QJsonObject roomFor(const QString &collection) const
	{
		for (const QJsonValue value : data["rooms"].toArray()) {
			auto obj = value.toObject();
			if (obj["collection"].toString() == collection) {
				return obj;
			}
		}
		return {};
	}
	void enter(const QJsonObject &room)
	{
		const auto name = room["collection"].toString();
		if (currentCollection() != name) {
			if (outputActive()) {
				notice("Finaliza la salida actual antes de cambiar de estudio.");
				return;
			}
			if (!collections().contains(name)) {
				notice("La colección se eliminó o se cambió de nombre en el editor avanzado.");
				return;
			}
			obs_frontend_set_current_scene_collection(name.toUtf8().constData());
			if (currentCollection() != name) {
				notice("No se pudo abrir esa colección de escenas.");
				return;
			}
		}
		const auto id = room["id"].toString();
		tchurch_broadcast_set_room(id.toUtf8().constData());
		notice({});
		mutateRooms(id, [](QJsonObject &r) {
			r["lastUsed"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
		});
		showEditor();
	}
	void create(bool recording, bool reusableDefault = false)
	{
		if (!valid) {
			notice("La biblioteca local no se pudo leer. El editor sigue disponible.");
			return;
		}
		if (outputActive()) {
			notice("Detén la salida activa antes de crear un estudio.");
			return;
		}
		notice({});
		QDialog d(this);
		d.setWindowTitle(reusableDefault ? "Nuevo estudio reutilizable" :
				 recording ? "Preparar grabación" : "Preparar transmisión");
		auto *form = new QFormLayout(&d);
		QLineEdit name;
		name.setMaxLength(80);
		name.setPlaceholderText(recording ? "Ej. Entrevista del domingo" : "Ej. Servicio del domingo");
		QComboBox kind;
		kind.addItems({"Una sola vez", "Reutilizable"});
		kind.setCurrentIndex(reusableDefault ? 1 : 0);
		QCheckBox plan("Guardar una fecha prevista en este equipo");
		QDateTimeEdit date(QDateTime::currentDateTime().addSecs(3600));
		date.setCalendarPopup(true);
		date.setDisplayFormat("dd/MM/yyyy HH:mm");
		date.setEnabled(false);
		QObject::connect(&plan, &QCheckBox::toggled, &date, &QWidget::setEnabled);
		form->addRow("Nombre del estudio", &name);
		form->addRow("Uso", &kind);
		form->addRow(&plan);
		form->addRow("Hora local", &date);
		auto *help = new QLabel(
			"Puedes cambiar escenas, añadir cámaras e invitar personas antes de iniciar la salida.");
		help->setWordWrap(true);
		form->addRow(help);
		QDialogButtonBox bb(QDialogButtonBox::Cancel | QDialogButtonBox::Ok);
		bb.button(QDialogButtonBox::Ok)->setText("Crear y entrar");
		bb.button(QDialogButtonBox::Ok)->setEnabled(false);
		QObject::connect(&name, &QLineEdit::textChanged, &d, [&](const QString &s) {
			bb.button(QDialogButtonBox::Ok)->setEnabled(!s.trimmed().isEmpty());
		});
		QObject::connect(&bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
		QObject::connect(&bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
		bb.button(QDialogButtonBox::Cancel)->setText("Cancelar");
		form->addRow(&bb);
		if (d.exec() != QDialog::Accepted) {
			return;
		}
		if (outputActive()) {
			notice("Se activó una salida. Finalízala antes de cambiar de estudio.");
			return;
		}
		const QString title = name.text().trimmed();
		if (title.isEmpty() || (plan.isChecked() && date.dateTime() <= QDateTime::currentDateTime())) {
			notice("Escribe un nombre y una fecha futura válida.");
			return;
		}
		const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		const auto collection = title + " · " + id.left(8);
		if (!obs_frontend_add_scene_collection(collection.toUtf8().constData())) {
			notice("No se pudo crear la colección de escenas.");
			return;
		}
		QJsonObject room{{"id", id},
				 {"title", title},
				 {"collection", collection},
				 {"type", recording ? "Grabación" : "Directo"},
				 {"reusable", kind.currentIndex() == 1},
				 {"used", false},
				 {"created", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
				 {"scheduled",
				  plan.isChecked() ? date.dateTime().toUTC().toString(Qt::ISODate) : QString()}};
		auto rooms = data["rooms"].toArray();
		rooms.prepend(room);
		data["rooms"] = rooms;
		if (save()) {
			enter(room);
		}
		refresh();
	}
	QStringList recordings() const
	{
		QStringList paths;
		for (const QJsonValue v : data["recordings"].toArray()) {
			const auto p = v.toString();
			if (QFileInfo(p).isFile() && !paths.contains(p)) {
				paths.append(p);
			}
		}
		char *directory = obs_frontend_get_current_record_output_path();
		QDir dir(QString::fromUtf8(directory ? directory : ""));
		bfree(directory);
		if (dir.isAbsolute()) {
			for (const auto &f : dir.entryInfoList({"*.mp4", "*.mov", "*.mkv", "*.flv", "*.m4v", "*.ts"},
							       QDir::Files, QDir::Time)) {
				if (!paths.contains(f.absoluteFilePath())) {
					paths.append(f.absoluteFilePath());
				}
			}
		}
		return paths;
	}
	QLabel *iconTile(HomeIcon icon, int side = 34)
	{
		auto *tile = new QLabel;
		tile->setObjectName("homeIconTile");
		tile->setFixedSize(side, side);
		tile->setAlignment(Qt::AlignCenter);
		tile->setPixmap(homeIcon(icon).pixmap(side - 14, side - 14));
		return tile;
	}
	QHBoxLayout *addResourceRow(HomeIcon icon, const QString &key, const QString &title, const QString &detail,
				    const QString &factLabel, const QString &fact)
	{
		auto *row = new QFrame;
		row->setObjectName("homeResourceRow");
		row->setMinimumHeight(66);
		auto *line = new QHBoxLayout(row);
		line->setContentsMargins(14, 9, 14, 9);
		line->setSpacing(12);
		line->addWidget(iconTile(icon));

		auto *identity = new QVBoxLayout;
		identity->setSpacing(3);
		auto *name = new HomeTitle(title);
		name->setObjectName("homeResourceTitle");
		identity->addWidget(name);
		if (!detail.isEmpty()) {
			auto *meta = new HomeTitle(detail);
			meta->setObjectName("homeQuiet");
			identity->addWidget(meta);
		}
		line->addLayout(identity, 1);

		if (!fact.isEmpty()) {
			auto *date = new QVBoxLayout;
			date->setSpacing(3);
			auto *caption = new QLabel(factLabel);
			caption->setObjectName("homeQuiet");
			auto *value = new QLabel(fact);
			value->setObjectName("homeDate");
			date->addWidget(caption);
			date->addWidget(value);
			line->addLayout(date);
			line->addSpacing(10);
		}
		auto *actions = new QHBoxLayout;
		actions->setSpacing(5);
		line->addLayout(actions);
		row->setProperty("homeResourceKey", key);
		libraryRows->addWidget(row);
		return actions;
	}
	void addRoom(const QJsonObject &room, int tab)
	{
		const auto roomId = room["id"].toString();
		const auto title = room["title"].toString();
		const auto type = room["type"].toString();
		const auto schedule = displayTime(room["scheduled"].toString());
		const auto lastUsed = displayTime(room["lastUsed"].toString());
		const auto destinations = room["destinations"].toString();
		QStringList detail;
		if (!type.isEmpty()) {
			detail << type;
		}
		if (!destinations.isEmpty()) {
			detail << destinations;
		}
		const bool useSchedule = !schedule.isEmpty() && (tab != 2 || lastUsed.isEmpty());
		if (useSchedule && !lastUsed.isEmpty()) {
			detail << "Última entrada " + lastUsed;
		} else if (!useSchedule && !schedule.isEmpty()) {
			detail << "Fecha prevista " + schedule;
		}
		const auto fact = useSchedule ? schedule : lastUsed;
		auto *actions = addResourceRow(HomeIcon::Studio, roomId, title, detail.join(" · "),
					       useSchedule ? "Fecha prevista" : "Última entrada", fact);
		auto *enterButton = button("Entrar");
		enterButton->setObjectName("homeEnter");
		enterButton->setAccessibleName("Entrar a " + title);
		enterButton->setProperty("homeResourceAction", "enter");
		actions->addWidget(enterButton);
		connect(enterButton, &QPushButton::clicked, this, [this, room] { enter(room); });

		auto *menuButton = button("⋯");
		menuButton->setObjectName("homeMore");
		menuButton->setAccessibleName("Opciones de " + title);
		menuButton->setToolTip(menuButton->accessibleName().toHtmlEscaped());
		menuButton->setProperty("homeResourceAction", "options");
		auto *menu = new QMenu(menuButton);
		menuButton->setMenu(menu);
		menu->addAction("Cambiar nombre", this, [this, roomId, title] {
			QDialog dialog(this);
			dialog.setWindowTitle("Nombre del estudio");
			QFormLayout form(&dialog);
			QLineEdit name(title);
			name.setMaxLength(80);
			form.addRow("Nombre", &name);
			QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
			buttons.button(QDialogButtonBox::Save)->setText("Guardar");
			buttons.button(QDialogButtonBox::Cancel)->setText("Cancelar");
			form.addRow(&buttons);
			connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
			connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
			if (dialog.exec() == QDialog::Accepted && !name.text().trimmed().isEmpty()) {
				mutateRooms(roomId, [&](QJsonObject &r) { r["title"] = name.text().trimmed(); });
				updateCurrentStudio();
				refresh();
			}
		});
		if (!room["reusable"].toBool()) {
			const bool used = room["used"].toBool();
			menu->addAction(used ? "Volver a activos" : "Marcar como utilizado", this, [this, roomId, used] {
				if (outputActive()) {
					notice("Finaliza la salida activa antes de cambiar el estudio.");
					return;
				}
				mutateRooms(roomId, [used](QJsonObject &r) { r["used"] = !used; });
				refresh();
			});
		}
		actions->addWidget(menuButton);
	}
	void addRecording(const QString &path)
	{
		const QFileInfo file(path);
		auto *actions = addResourceRow(HomeIcon::File, path, file.fileName(),
					       QString::number(file.size() / 1048576.0, 'f', 1) + " MB",
					       "Guardada", file.lastModified().toString("dd/MM/yyyy · HH:mm"));
		auto *play = button("Ver");
		play->setObjectName("homeEnter");
		play->setAccessibleName("Ver " + file.fileName());
		play->setProperty("homeResourceAction", "play");
		auto *cut = button("Clips");
		cut->setAccessibleName("Crear clips de " + file.fileName());
		cut->setProperty("homeResourceAction", "clips");
		actions->addWidget(play);
		actions->addWidget(cut);
		connect(play, &QPushButton::clicked, this, [path] { tchurch_preview_recording(path.toUtf8().constData()); });
		connect(cut, &QPushButton::clicked, this, [path] { tchurch_open_clips(path.toUtf8().constData()); });
	}
	void addEmptyState(int tab)
	{
		static const QStringList titles{"Todavía no hay estudios reutilizables", "No hay estudios próximos o activos",
						"Todavía no hay estudios en el historial", "Todavía no hay grabaciones"};
		static const QStringList details{
			"Guarda un estudio para volver a usar sus escenas.",
			"Aquí aparecen los estudios de una sola vez que prepares en este equipo.",
			"Las emisiones y grabaciones de una sola vez aparecen aquí cuando terminan.",
			"Las grabaciones que guardes en este equipo aparecen aquí."};
		auto *empty = new QWidget;
		empty->setObjectName("homeEmpty");
		const bool filtering = !search->text().trimmed().isEmpty();
		empty->setMinimumHeight(130);
		auto *box = new QVBoxLayout(empty);
		box->setAlignment(Qt::AlignCenter);
		box->setContentsMargins(18, 13, 18, 15);
		box->setSpacing(5);
		box->addWidget(iconTile(tab == 3 ? HomeIcon::File : HomeIcon::Studio, 35),
			       0, Qt::AlignHCenter);
		auto *title = new QLabel(filtering ? QString("Sin resultados") : titles[tab]);
		title->setObjectName("homeEmptyTitle");
		title->setAlignment(Qt::AlignCenter);
		box->addWidget(title);
		auto *detail = new QLabel(filtering ? QString("Prueba con otro nombre.") : details[tab]);
		detail->setObjectName("homeQuiet");
		detail->setAlignment(Qt::AlignCenter);
		detail->setWordWrap(true);
		box->addWidget(detail);
		if (filtering) {
			auto *clear = button("Limpiar búsqueda");
			clear->setObjectName("homeEnter");
			box->addWidget(clear, 0, Qt::AlignHCenter);
			connect(
				clear, &QPushButton::clicked, this,
				[this] {
					search->setFocus();
					search->clear();
				},
				Qt::QueuedConnection);
		} else if (tab == 1) {
			auto *agenda = button("Abrir agenda");
			agenda->setObjectName("homeEnter");
			box->addWidget(agenda, 0, Qt::AlignHCenter);
			connect(agenda, &QPushButton::clicked, this, [] { tchurch_broadcast_open_service("agenda"); });
		}
		libraryRows->addWidget(empty);
	}
	void refresh(bool keepPosition = true)
	{
		const auto tab = tabs->currentIndex();
		newStudio->setVisible(tab == 0);
		const auto query = search->text().trimmed();
		const auto matches = [&query](const QString &title) { return title.contains(query, Qt::CaseInsensitive); };
		const auto position = keepPosition && displayedTab == tab ?
					      libraryScroll->verticalScrollBar()->value() : 0;
		QString focusedKey, focusedAction;
		if (auto *control = QApplication::focusWidget(); control && libraryScroll->isAncestorOf(control)) {
			focusedAction = control->property("homeResourceAction").toString();
			for (auto *parent = control; parent && parent != libraryScroll; parent = parent->parentWidget()) {
				focusedKey = parent->property("homeResourceKey").toString();
				if (!focusedKey.isEmpty()) {
					break;
				}
			}
		}
		while (auto *item = libraryRows->takeAt(0)) {
			delete item->widget();
			delete item;
		}
		if (tab == 3) {
			for (const auto &path : recordings()) {
				if (matches(QFileInfo(path).fileName())) {
					addRecording(path);
				}
			}
		} else {
			QList<QJsonObject> rooms;
			for (const QJsonValue value : data["rooms"].toArray()) {
				const auto room = value.toObject();
				const bool reusable = room["reusable"].toBool();
				const bool used = room["used"].toBool();
				if (matches(room["title"].toString()) &&
				    ((tab == 0 && reusable) || (tab == 1 && !reusable && !used) ||
				     (tab == 2 && !reusable && used))) {
					rooms.append(room);
				}
			}
			if (tab == 1) {
				const auto schedule = [](const QJsonObject &room) {
					return QDateTime::fromString(room["scheduled"].toString(), Qt::ISODate);
				};
				std::stable_sort(rooms.begin(), rooms.end(), [&schedule](const auto &a, const auto &b) {
					const auto first = schedule(a);
					const auto second = schedule(b);
					return first.isValid() && (!second.isValid() || first < second);
				});
			}
			for (const auto &room : rooms) {
				addRoom(room, tab);
			}
		}
		if (!libraryRows->count()) {
			addEmptyState(tab);
		}
		displayedTab = tab;
		int contentHeight = 0;
		for (int row = 0; row < libraryRows->count(); ++row) {
			auto *widget = libraryRows->itemAt(row)->widget();
			widget->show();
			contentHeight += std::max(widget->minimumHeight(), widget->sizeHint().height());
		}
		libraryRows->activate();
		libraryScroll->setMaximumHeight(std::max(70, contentHeight));
		auto *panel = libraryScroll->parentWidget();
		const auto margins = panel->layout()->contentsMargins();
		panel->setMaximumHeight(libraryScroll->maximumHeight() + tabs->sizeHint().height() + margins.top() +
					margins.bottom() + 2 * panel->layout()->spacing() + 3);
		libraryScroll->verticalScrollBar()->setValue(position);
		if (!focusedKey.isEmpty()) {
			for (const auto *row : libraryScroll->widget()->findChildren<QFrame *>()) {
				if (row->property("homeResourceKey").toString() != focusedKey) {
					continue;
				}
				for (auto *control : row->findChildren<QPushButton *>()) {
					if (control->property("homeResourceAction").toString() == focusedAction) {
						control->setFocus(Qt::OtherFocusReason);
						return;
					}
				}
				break;
			}
			search->setFocus(Qt::OtherFocusReason);
		}
	}
	void build()
	{
		setObjectName("tchurchHome");
		setStyleSheet(QStringLiteral(R"(
QDialog#tchurchHome{background:#f7f6fa;color:#252438}
QDialog#tchurchHome QLabel{color:#252438}
QDialog#tchurchHome QLabel#homeBrand{font-size:13px;font-weight:700;color:#faf8ff}
QDialog#tchurchHome QLabel#homeToolsLabel{font-size:12px;font-weight:650;color:#c9c0dc}
QDialog#tchurchHome QLabel#homeHeading{font-size:28px;font-weight:700}
QDialog#tchurchHome QLabel#homeSection{font-size:17px;font-weight:650}
QDialog#tchurchHome QLabel#homeQuiet{font-size:12px;color:#5f5c70}
QDialog#tchurchHome QLabel#homeDate{font-size:12px;color:#36344a}
QDialog#tchurchHome QLabel#homeResourceTitle,QDialog#tchurchHome QLabel#homeEmptyTitle{font-size:15px;font-weight:650}
QDialog#tchurchHome QLabel#homeOutput{background:#eeedf3;color:#504c61;padding:6px 10px;border-radius:8px;font-size:12px;font-weight:600}
QDialog#tchurchHome QLabel#homeOutput[active="true"]{background:#fae7ea;color:#972c45}
QDialog#tchurchHome QLabel#homeNotice{background:#fae9ec;color:#8a3045;border:1px solid #e7cbd4;border-radius:7px;padding:8px 10px}
QDialog#tchurchHome QPushButton{background:#fff;color:#353147;border:1px solid #d9d6e3;border-radius:7px;padding:5px 12px;font-size:13px}
QDialog#tchurchHome QPushButton:hover{background:#f1edf8;border-color:#bcb0d9}
QDialog#tchurchHome QPushButton:focus{border-color:#7966b7}
QDialog#tchurchHome QPushButton:pressed{background:#e8e1f6}
QDialog#tchurchHome QPushButton:disabled{background:#ebebf0;color:#686576;border-color:#dedce6}
QDialog#tchurchHome QPushButton#homeEnter{background:#f2edf9;color:#4d3b87;border-color:#d9cee9; font-weight:600}
QDialog#tchurchHome QPushButton#homeEnter:hover,QDialog#tchurchHome QPushButton#homeEnter:focus{background:#eee6f9;border-color:#8e78c6}
QFrame#homeSidebar{background:#201a32;border:0}
QFrame#homeSidebarRule{background:#49405a;border:0;max-height:1px}
QDialog#tchurchHome QPushButton#homeUtility{background:transparent;border:1px solid transparent;color:#f4effd;padding:6px 8px;text-align:left}
QDialog#tchurchHome QPushButton#homeUtility:hover{background:#372c4e}
QDialog#tchurchHome QPushButton#homeUtility:focus{background:#372c4e;border-color:#b4a1e0}
QDialog#tchurchHome QPushButton#homeUtility:pressed{background:#483862}
QFrame#homeResume{background:#efeaf8;border:1px solid #e3dbef;border-radius:12px}
QDialog#tchurchHome QLabel#homeCurrentLabel{font-size:12px;font-weight:650;color:#584580}
QDialog#tchurchHome QLabel#homeCurrentTitle{font-size:22px;font-weight:700;color:#292039}
QDialog#tchurchHome QLabel#homeResumeIcon{background:#e2d8f1;border-radius:10px}
QDialog#tchurchHome QPushButton#homeResumeAction{background:#55429d;border-color:#55429d;color:#fff;font-weight:650;padding:6px 13px}
QDialog#tchurchHome QPushButton#homeResumeAction:hover{background:#463482}
QDialog#tchurchHome QPushButton#homeResumeAction:focus{border-color:#1d1538}
QDialog#tchurchHome QPushButton#homeResumeAction:pressed{background:#392968}
QDialog#tchurchHome QPushButton#homeMore{font-size:18px;padding:0 5px}
QDialog#tchurchHome QPushButton::menu-indicator{image:none;width:0}
QFrame#homeCreate{background:#fff;border:1px solid #d9d6e3;border-radius:10px}
QFrame#homeCreatePrimary{background:#fbf8ff;border:1px solid #cfc1e7;border-radius:10px}
QDialog#tchurchHome QPushButton#homeCreateHit,QDialog#tchurchHome QPushButton#createLive{background:transparent;border:2px solid transparent;padding:0;margin:0;border-radius:10px}
QDialog#tchurchHome QPushButton#homeCreateHit:hover,QDialog#tchurchHome QPushButton#createLive:hover{background:rgba(89,65,154,14);border-color:#c7b9e0}
QDialog#tchurchHome QPushButton#homeCreateHit:focus,QDialog#tchurchHome QPushButton#createLive:focus{border-color:#7966b7}
QDialog#tchurchHome QPushButton#homeCreateHit:pressed,QDialog#tchurchHome QPushButton#createLive:pressed{background:rgba(89,65,154,28)}
QDialog#tchurchHome QLabel#homeActionTitle{font-size:13px;font-weight:650}
QDialog#tchurchHome QLabel#homeActionDetail{font-size:12px;color:#5b576b}
QDialog#tchurchHome QLabel#homeIconTile{background:#f0ebf7;border-radius:7px}
QFrame#homeCreatePrimary QLabel#homeIconTile{background:#e8dff5}
QFrame#homeRule{border:0;background:#dfdce7;max-height:1px}
QFrame#homeLibrary{background:#fff;border:1px solid #e0dce8;border-radius:10px}
QScrollArea#homeLibraryScroll,QWidget#homeLibraryRows{background:#fff;border:0}
QFrame#homeResourceRow{background:#fff;border:0;border-bottom:1px solid #eeeaf2}
QDialog#tchurchHome QLineEdit#homeSearch{background:#fff;color:#29253a;placeholder-text-color:#655e74;border:1px solid #d9d6e3;border-radius:7px;padding:5px 8px;font-size:13px}
QDialog#tchurchHome QLineEdit#homeSearch:focus{border-color:#7966b7}
QDialog#tchurchHome QTabBar::tab{color:#5b566f;background:transparent;border:1px solid transparent;border-radius:6px;padding:7px 10px;margin-right:4px;font-size:13px}
QDialog#tchurchHome QTabBar::tab:hover{background:#f4f1f9;color:#473679}
QDialog#tchurchHome QTabBar::tab:selected{background:#ede7f7;color:#4b3b86;font-weight:650}
QDialog#tchurchHome QTabBar::tab:focus{border-color:#8973c2}
)"));
		setWindowTitle("Inicio · Tchurch Studio");
		setWindowModality(Qt::NonModal);
		setMinimumSize(760, 540);
		resize(970, 630);
		auto *shell = new QHBoxLayout(this);
		shell->setContentsMargins(0, 0, 0, 0);
		shell->setSpacing(0);
		auto *sidebar = new QFrame;
		sidebar->setObjectName("homeSidebar");
		sidebar->setFixedWidth(164);
		auto *utilities = new QVBoxLayout(sidebar);
		utilities->setContentsMargins(13, 20, 13, 18);
		utilities->setSpacing(6);
		shell->addWidget(sidebar);

		auto *brand = new QHBoxLayout;
		brand->setSpacing(6);
		const auto appIcon = QIcon(":/tchurch/Studio.ico");
		auto *brandIcon = new QLabel;
		const auto brandMark = appIcon.isNull() ? homeIcon(HomeIcon::Studio, QColor("#d8c9fb")) : appIcon;
		brandIcon->setPixmap(brandMark.pixmap(25, 25));
		brandIcon->setFixedSize(25, 25);
		brand->addWidget(brandIcon);
		auto *brandName = new QLabel("Tchurch Studio");
		brandName->setObjectName("homeBrand");
		brand->addWidget(brandName, 1);
		utilities->addLayout(brand);
		utilities->addSpacing(12);
		auto *sideRule = new QFrame;
		sideRule->setObjectName("homeSidebarRule");
		sideRule->setFixedHeight(1);
		utilities->addWidget(sideRule);
		utilities->addSpacing(11);
		auto *toolsLabel = new QLabel("Herramientas");
		toolsLabel->setObjectName("homeToolsLabel");
		toolsLabel->setContentsMargins(7, 0, 0, 0);
		utilities->addWidget(toolsLabel);

		auto *content = new QWidget;
		shell->addWidget(content, 1);
		auto *root = new QVBoxLayout(content);
		root->setContentsMargins(23, 17, 23, 17);
		root->setSpacing(13);
		auto *top = new QHBoxLayout;
		auto *heading = new QLabel("Inicio");
		heading->setObjectName("homeHeading");
		top->addWidget(heading);
		top->addStretch();
		outputBadge = new QLabel;
		outputBadge->setObjectName("homeOutput");
		top->addWidget(outputBadge);
		root->addLayout(top);

		auto *resume = new QFrame;
		resume->setObjectName("homeResume");
		resume->setMinimumHeight(86);
		auto *resumeLine = new QHBoxLayout(resume);
		resumeLine->setContentsMargins(15, 12, 15, 12);
		resumeLine->setSpacing(12);
		auto *resumeIcon = iconTile(HomeIcon::Studio, 45);
		resumeIcon->setObjectName("homeResumeIcon");
		resumeLine->addWidget(resumeIcon);
		auto *activeStudio = new QVBoxLayout;
		activeStudio->setSpacing(2);
		studioLabel = new QLabel;
		studioLabel->setObjectName("homeCurrentLabel");
		activeStudio->addWidget(studioLabel);
		studioTitle = new HomeTitle(QString{});
		studioTitle->setObjectName("homeCurrentTitle");
		activeStudio->addWidget(studioTitle);
		resumeLine->addLayout(activeStudio, 1);
		auto *editor = button("Volver al editor");
		editor->setObjectName("homeResumeAction");
		editor->setMinimumHeight(38);
		editor->setIcon(homeIcon(HomeIcon::Arrow, QColor("#ffffff")));
		editor->setIconSize(QSize(16, 16));
		resumeLine->addWidget(editor);
		connect(editor, &QPushButton::clicked, this, [this] { showEditor(); });
		root->addWidget(resume);

		auto *creation = new QWidget;
		auto *creationLayout = new QVBoxLayout(creation);
		creationLayout->setContentsMargins(0, 0, 0, 0);
		creationLayout->setSpacing(9);
		auto *createTitle = new QLabel("Crear una sesión");
		createTitle->setObjectName("homeSection");
		creationLayout->addWidget(createTitle);
		auto *cards = new QHBoxLayout;
		cards->setSpacing(8);
		creationLayout->addLayout(cards);
		root->addWidget(creation);
		auto card = [&](const QString &title, const QString &detail, HomeIcon icon, bool primary, auto action) {
			auto *control = new HomeAction(title, detail, primary);
			auto *line = new QHBoxLayout(control);
			line->setContentsMargins(7, 8, 7, 8);
			line->setSpacing(5);
			auto *badge = iconTile(icon, 29);
			badge->setAttribute(Qt::WA_TransparentForMouseEvents);
			line->addWidget(badge);
			auto *copy = new QVBoxLayout;
			copy->setSpacing(3);
			auto *name = new HomeTitle(title);
			name->setObjectName("homeActionTitle");
			name->setAttribute(Qt::WA_TransparentForMouseEvents);
			copy->addWidget(name);
			auto *description = new HomeTitle(detail);
			description->setObjectName("homeActionDetail");
			description->setAttribute(Qt::WA_TransparentForMouseEvents);
			copy->addWidget(description);
			line->addLayout(copy, 1);
			cards->addWidget(control, primary ? 11 : 10);
			control->button()->raise();
			connect(control->button(), &QPushButton::clicked, this, action);
		};
		card("Transmisión en vivo", "Prepara un directo", HomeIcon::Live, true, [this] { create(false); });
		card("Grabar sin emitir", "Graba en este equipo", HomeIcon::Record, false, [this] { create(true); });
		card("Crear webinar", "Configura el registro", HomeIcon::Webinar, false,
		     [] { tchurch_broadcast_open_service("webinars"); });

		auto utility = [&](const QString &label, HomeIcon icon, auto action) {
			auto *control = button(label);
			control->setObjectName("homeUtility");
			control->setIcon(homeIcon(icon, QColor("#d8c9fb")));
			control->setIconSize(QSize(16, 16));
			utilities->addWidget(control);
			connect(control, &QPushButton::clicked, this, action);
		};
		utility("Agenda", HomeIcon::Calendar, [] { tchurch_broadcast_open_service("agenda"); });
		utility("Destinos", HomeIcon::Destinations, [] { tchurch_broadcast_open_service("destinations"); });
		utility("Miembros", HomeIcon::Members, [] { tchurch_broadcast_open_service("members"); });
		utility("Clips", HomeIcon::Clips, [] { tchurch_open_clips(nullptr); });
		utilities->addStretch();

		auto *separator = new QFrame;
		separator->setObjectName("homeRule");
		separator->setFixedHeight(1);
		root->addWidget(separator);

		auto *libraryHeader = new QHBoxLayout;
		auto *libraryTitle = new QLabel("Estudios y grabaciones");
		libraryTitle->setObjectName("homeSection");
		libraryHeader->addWidget(libraryTitle);
		libraryHeader->addStretch();
		search = new QLineEdit;
		search->setObjectName("homeSearch");
		search->setAccessibleName("Buscar por nombre");
		search->setPlaceholderText("Buscar por nombre");
		search->setClearButtonEnabled(true);
		search->setMaximumWidth(166);
		search->setMinimumWidth(126);
		search->setMinimumHeight(34);
		newStudio = button("Nuevo estudio");
		newStudio->setObjectName("homeEnter");
		newStudio->setIcon(homeIcon(HomeIcon::Plus));
		newStudio->setIconSize(QSize(16, 16));
		connect(newStudio, &QPushButton::clicked, this, [this] { create(false, true); });
		libraryHeader->addWidget(newStudio);
		libraryHeader->addWidget(search);
		root->addLayout(libraryHeader);

		auto *library = new QFrame;
		library->setObjectName("homeLibrary");
		auto *libraryLayout = new QVBoxLayout(library);
		libraryLayout->setContentsMargins(8, 8, 8, 8);
		libraryLayout->setSpacing(6);
		tabs = new QTabBar;
		tabs->setAccessibleName("Estudios y grabaciones");
		tabs->setExpanding(false);
		tabs->setDrawBase(false);
		tabs->setUsesScrollButtons(true);
		for (const auto &name : QStringList{"Estudios reutilizables", "Próximos y activos", "Historial", "Grabaciones"}) {
			tabs->addTab(name);
		}
		libraryLayout->addWidget(tabs, 0, Qt::AlignLeft);
		auto *rowRule = new QFrame;
		rowRule->setObjectName("homeRule");
		rowRule->setFixedHeight(1);
		libraryLayout->addWidget(rowRule);
		libraryScroll = new QScrollArea;
		libraryScroll->setObjectName("homeLibraryScroll");
		libraryScroll->setFrameShape(QFrame::NoFrame);
		libraryScroll->setWidgetResizable(true);
		libraryScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		libraryScroll->setMinimumHeight(70);
		auto *rowContainer = new QWidget;
		rowContainer->setObjectName("homeLibraryRows");
		libraryRows = new QVBoxLayout(rowContainer);
		libraryRows->setContentsMargins(0, 0, 0, 0);
		libraryRows->setSpacing(0);
		libraryRows->setAlignment(Qt::AlignTop);
		libraryScroll->setWidget(rowContainer);
		libraryLayout->addWidget(libraryScroll);
		root->addWidget(library, 1);

		status = new QLabel;
		status->setObjectName("homeNotice");
		status->setTextFormat(Qt::PlainText);
		status->setWordWrap(true);
		status->hide();
		root->addWidget(status);
		root->addStretch();
		editor->setFocus(Qt::OtherFocusReason);
	}
public:
	explicit Home(QWidget *parent) : QDialog(parent)
	{
		build();
		QFile file(storePath());
		if (file.exists()) {
			if (!file.open(QIODevice::ReadOnly)) {
				valid = false;
			} else {
				QJsonParseError parse;
				auto doc = QJsonDocument::fromJson(file.readAll(), &parse);
				valid = doc.isObject() && parse.error == QJsonParseError::NoError;
				if (valid) {
					data = doc.object();
				}
			}
		}
		auto *outputWatch = new QTimer(this);
		outputWatch->setInterval(800);
		connect(outputWatch, &QTimer::timeout, this, [this] {
			if (isVisible()) {
				updateOutputBadge();
			}
			const bool running = tchurch_broadcast_active_outputs() > 0;
			if (running && !multipleActive) {
				multipleRoom = roomFor(currentCollection())["id"].toString();
			}
			if (!running && multipleActive && !multipleRoom.isEmpty()) {
				mutateRooms(multipleRoom, [](QJsonObject &r) {
					if (!r["reusable"].toBool()) {
						r["used"] = true;
					}
				});
				multipleRoom.clear();
				refresh();
			}
			multipleActive = running;
		});
		outputWatch->start();
		connect(tabs, &QTabBar::currentChanged, this, [this] {
			if (valid) {
				notice({});
			}
			const QSignalBlocker blocked(search);
			search->clear();
			refresh();
		});
		connect(search, &QLineEdit::textChanged, this, [this] { refresh(false); });
		updateOutputBadge();
		updateCurrentStudio();
		refresh();
		if (!valid) {
			notice("No se pudo leer la biblioteca local. Se conservará el archivo original.");
		}
	}
	void enterScheduled(const QString &event, const QString &title, const QString &iso, const QString &destinations)
	{
		if (!valid || QUuid(event).isNull() || title.trimmed().isEmpty() ||
		    !QDateTime::fromString(iso, Qt::ISODate).isValid()) {
			return;
		}
		showHome();
		if (outputActive()) {
			notice("Finaliza la salida activa antes de abrir otra emisión.");
			return;
		}
		auto rooms = data["rooms"].toArray();
		QJsonObject room;
		qsizetype index = -1;
		for (qsizetype i = 0; i < rooms.size(); ++i) {
			if (rooms[i].toObject()["eventId"].toString() == event) {
				room = rooms[i].toObject();
				index = i;
				break;
			}
		}
		if (index < 0) {
			const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
			const QString collection = title.left(80) + " · " + id.left(8);
			if (!obs_frontend_add_scene_collection(collection.toUtf8().constData())) {
				notice("No se pudo crear la colección de esta emisión.");
				return;
			}
			room = {{"id", id},
				{"eventId", event},
				{"collection", collection},
				{"type", "Directo programado"},
				{"reusable", false},
				{"used", false},
				{"created", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
		}
		room["title"] = title.trimmed().left(100);
		room["scheduled"] = iso;
		room["destinations"] = destinations.left(200);
		if (index < 0) {
			rooms.prepend(room);
		} else {
			rooms[index] = room;
		}
		data["rooms"] = rooms;
		if (save()) {
			enter(room);
		}
	}
	void showHome()
	{
		updateOutputBadge();
		updateCurrentStudio();
		refresh();
		show();
		raise();
		activateWindow();
	}
	void eventReceived(enum obs_frontend_event e)
	{
		if (e == OBS_FRONTEND_EVENT_STREAMING_STARTED || e == OBS_FRONTEND_EVENT_RECORDING_STARTED) {
			sessionAtStart = roomFor(currentCollection())["id"].toString();
			return;
		}
		if (e == OBS_FRONTEND_EVENT_RECORDING_STOPPED) {
			char *path = obs_frontend_get_last_recording();
			const auto value = QString::fromUtf8(path ? path : "");
			bfree(path);
			if (!value.isEmpty() && QFileInfo(value).isFile() && lastRecording != value) {
				lastRecording = value;
				auto items = data["recordings"].toArray();
				if (!items.contains(value)) {
					items.prepend(value);
				}
				data["recordings"] = items;
				save();
			}
		}
		if (e == OBS_FRONTEND_EVENT_STREAMING_STOPPED || e == OBS_FRONTEND_EVENT_RECORDING_STOPPED) {
			if (!sessionAtStart.isEmpty()) {
				mutateRooms(sessionAtStart, [](QJsonObject &r) {
					if (!r["reusable"].toBool()) {
						r["used"] = true;
					}
				});
			}
			refresh();
		} else if (e == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED) {
			auto r = roomFor(currentCollection());
			tchurch_broadcast_set_room(r["id"].toString().toUtf8().constData());
			updateCurrentStudio();
		}
	}
};
QPointer<Home> window;
void onEvent(enum obs_frontend_event e, void *)
{
	if (e == OBS_FRONTEND_EVENT_EXIT) {
		obs_frontend_remove_event_callback(onEvent, nullptr);
		return;
	}
	if (window) {
		QMetaObject::invokeMethod(
			window,
			[e] {
				if (window) {
					window->eventReceived(e);
				}
			},
			Qt::QueuedConnection);
	}
}
} // namespace
extern "C" void tchurch_home_initialize(void)
{
	if (window) {
		return;
	}
	window = new Home(static_cast<QWidget *>(obs_frontend_get_main_window()));
	obs_frontend_add_event_callback(onEvent, nullptr);
	window->eventReceived(OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED);
}
extern "C" void tchurch_open_home(void)
{
	tchurch_home_initialize();
	if (window) {
		window->showHome();
	}
}

extern "C" void tchurch_home_enter_scheduled(const char *eventId, const char *title, const char *isoDate,
					     const char *summary)
{
	const QString id = QString::fromUtf8(eventId ? eventId : ""), n = QString::fromUtf8(title ? title : ""),
		      t = QString::fromUtf8(isoDate ? isoDate : ""),
		      targets = QString::fromUtf8(summary ? summary : "");
	QMetaObject::invokeMethod(
		qApp,
		[id, n, t, targets] {
			tchurch_home_initialize();
			if (window) {
				window->enterScheduled(id, n, t, targets);
			}
		},
		Qt::QueuedConnection);
}
