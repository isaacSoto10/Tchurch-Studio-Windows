// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "Panel.hpp"
#include "../widgets/TchurchPersonalMusic.hpp"
#include <QMenu>
#include <QWidgetAction>
#include <QListWidget>
#include <QLabel>
#include <QSlider>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTimer>
#include <QSignalBlocker>
#include <QCheckBox>
#include <QPointer>
#include <QShortcut>
#include <QFileInfo>

namespace tcwin {
namespace {
using Music = tchurch::PersonalMusic;
class Library final : public QWidget {
	QPointer<QMenu> host;
	QLabel *title, *status, *db, *empty;
	QPushButton *play, *remove, *repeat;
	QSlider *volume;
	QListWidget *tracks;
	QLineEdit *filter;
	QStringList ids;
	QTimer watch;
	bool changing = false;
	void refresh()
	{
		const auto data = Music::refresh();
		if (data.titles != ids) {
			auto before = tracks->currentRow();
			tracks->clear();
			ids = data.titles;
			for (int i = 0; i < ids.size(); ++i) {
				auto *entry = new QListWidgetItem(
					QString::number(i + 1).rightJustified(2, '0') + "    " + ids[i], tracks);
				entry->setToolTip(ids[i].toHtmlEscaped());
				entry->setSizeHint(QSize(0, 36));
			}
			tracks->setCurrentRow(before >= 0 && before < ids.size() ? before : data.selected);
			filterTracks();
		}
		QString name = data.titles.value(data.selected, "Sin pista seleccionada");
		title->setText(title->fontMetrics().elidedText(name, Qt::ElideRight, 326));
		title->setToolTip(name.toHtmlEscaped());
		OBSSourceAutoRelease source = Music::acquireInput();
		bool muted = source && obs_source_muted(source);
		const bool routed = source && (obs_source_get_audio_mixers(source) & 1u) &&
				    obs_source_get_monitoring_type(source) != OBS_MONITORING_TYPE_MONITOR_ONLY;
		const bool monitored = source && obs_source_get_monitoring_type(source) != OBS_MONITORING_TYPE_NONE;
		const auto route = muted                 ? "Silenciada"
				   : routed && monitored ? "Programa y escucha local"
				   : routed              ? "Solo Programa"
				   : monitored           ? "Solo escucha local"
							 : "Fuera de la mezcla";
		if (!data.message.isEmpty()) {
			status->setText(data.message);
		} else if (data.playing) {
			status->setText(QString("Reproduciendo · ") + route);
		} else {
			status->setText(data.available
						? (source ? "En pausa" : "Lista · pulsa una pista para reproducirla")
						: "Añade tus propios archivos de audio.");
		}
		play->setText(data.playing ? "Pausar" : source ? "Reanudar" : "Reproducir");
		for (auto *c :
		     {static_cast<QWidget *>(volume), static_cast<QWidget *>(play), static_cast<QWidget *>(repeat)}) {
			c->setEnabled(data.available);
		}
		if (!volume->isSliderDown()) {
			const QSignalBlocker blocked(volume);
			volume->setValue(data.volumeDb);
		}
		db->setText(QString("%1 dB").arg(data.volumeDb));
		const QSignalBlocker blocked(repeat);
		repeat->setChecked(data.loop);
		remove->setEnabled(tracks->currentRow() >= 0 &&
				   (!source || data.selected != tracks->currentRow() || !data.playing));
		remove->setToolTip(remove->isEnabled() ? "Retirar la pista elegida sin borrar el archivo."
						       : "Pausa la pista antes de retirarla.");
	}
	void filterTracks()
	{
		int matches = 0;
		for (int i = 0; i < ids.size(); ++i) {
			bool hidden = !ids[i].contains(filter->text().simplified(), Qt::CaseInsensitive);
			tracks->item(i)->setHidden(hidden);
			if (!hidden) {
				++matches;
			}
		}
		empty->setText(ids.isEmpty() ? "Suelta audios en Música o en la fila inferior."
					     : "Ninguna pista coincide con la búsqueda.");
		empty->setVisible(!matches);
		tracks->setVisible(matches > 0);
		if (tracks->currentRow() >= 0 && tracks->currentItem()->isHidden()) {
			tracks->setCurrentRow(-1);
		}
	}
	void choose(int n)
	{
		if (n < 0 || n >= ids.size() || changing) {
			return;
		}
		auto s = Music::status();
		if (s.titles.value(n) != ids[n]) {
			refresh();
			return;
		}
		changing = true;
		if (n == s.selected) {
			Music::toggle();
		} else {
			Music::select(n);
		}
		changing = false;
		refresh();
	}

public:
	explicit Library(QMenu *menu) : host(menu)
	{
		setFixedSize(372, 448);
		auto *l = ui::body(this, 14);
		auto *top = ui::row(l);
		auto *heading = ui::label(top, "Música", "title", false);
		top->setStretchFactor(heading, 1);
		auto *add = ui::button(
			top, "＋ Añadir",
			[this] {
				if (host) {
					host->close();
				}
				QTimer::singleShot(0, qApp, [] { pickMedia(true); });
			},
			"primary");
		add->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
		title = ui::label(l, "", "normal", false);
		title->setStyleSheet("font-weight:650;font-size:15px;");
		status = ui::label(l, "", "notice");
		status->setMinimumHeight(20);
		auto *controls = ui::row(l);
		play = ui::button(
			controls, "Reproducir",
			[this] {
				Music::toggle();
				refresh();
			},
			"good");
		repeat = ui::button(controls, "Repetir", {});
		repeat->setCheckable(true);
		connect(repeat, &QPushButton::clicked, this, [](bool on) { Music::setLoop(on); });
		auto *row = ui::row(l);
		ui::label(row, "Volumen", "muted", false);
		volume = new QSlider(Qt::Horizontal);
		volume->setRange(-60, 0);
		volume->setPageStep(3);
		volume->setAccessibleName("Volumen de música");
		row->addWidget(volume, 1);
		db = ui::label(row, "", "normal", false);
		db->setMinimumWidth(45);
		connect(volume, &QSlider::valueChanged, this, [this](int v) {
			Music::setVolumeDb(v);
			db->setText(QString("%1 dB").arg(v));
		});
		filter = ui::input(l, "Buscar una canción…");
		filter->setObjectName("tcMusicSearch");
		filter->setFixedHeight(36);
		empty = ui::label(l, "", "muted");
		tracks = new QListWidget;
		tracks->setObjectName("tcTrackList");
		tracks->setAccessibleName("Canciones del programa");
		tracks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		tracks->setUniformItemSizes(true);
		tracks->setTextElideMode(Qt::ElideMiddle);
		tracks->setStyleSheet(
			"QListWidget::item{border-radius:5px;padding:0 7px;} QListWidget::item:hover{background:#393955;color:white;} QListWidget::item:selected{background:#524890;color:white;}");
		l->addWidget(tracks, 2);
		connect(filter, &QLineEdit::textChanged, this, [this] { filterTracks(); });
		connect(filter, &QLineEdit::returnPressed, this, [this] {
			for (int i = 0; i < tracks->count(); ++i) {
				if (!tracks->item(i)->isHidden()) {
					tracks->setCurrentRow(i);
					choose(i);
					break;
				}
			}
		});
		connect(tracks, &QListWidget::itemClicked, this,
			[this](QListWidgetItem *e) { choose(tracks->row(e)); });
		auto *enter = new QShortcut(QKeySequence(Qt::Key_Return), tracks);
		enter->setContext(Qt::WidgetShortcut);
		connect(enter, &QShortcut::activated, this, [this] { choose(tracks->currentRow()); });
		auto *bottom = ui::row(l);
		remove = ui::button(
			bottom, "Retirar de Música",
			[this] {
				const int i = tracks->currentRow();
				if (i < 0 || i >= ids.size()) {
					return;
				}
				auto failure = retireMusic(i, ids[i]);
				if (!failure.isEmpty()) {
					note(failure);
				} else {
					Music::reload();
					refresh();
				}
			},
			"quiet");
		ui::button(bottom, "Cerrar", [this] {
			if (host) {
				host->close();
			}
		});
		empty->setAlignment(Qt::AlignCenter);
		Music::reload();
		filterTracks();
		refresh();
		connect(&watch, &QTimer::timeout, this, [this] { refresh(); });
		watch.start(260);
	}
};
} // namespace
void musicMenu(QMenu *menu)
{
	menu->clear();
	auto *action = new QWidgetAction(menu);
	action->setDefaultWidget(new Library(menu));
	menu->addAction(action);
}
} // namespace tcwin
