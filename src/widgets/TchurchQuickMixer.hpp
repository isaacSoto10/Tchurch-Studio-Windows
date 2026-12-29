// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "TchurchPersonalMusic.hpp"
#include "Studio.hpp"
#include <QCheckBox>

#include <components/AbsoluteSlider.hpp>
#include <components/VolumeMeter.hpp>
#include <obs-frontend-api.h>
#include <obs.hpp>

#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace tchurch {

class QuickMixer final : public QWidget {
	class Row final : public QWidget {
		OBSWeakSource weak;
		QLabel *name;
		QLabel *percentage;
		AbsoluteSlider *volume;
		QPushButton *mute;
		QCheckBox *program, *monitor;
		QPointer<VolumeMeter> meter;
		std::function<void()> changed;
		QString label;
		bool personalMusic;
		bool wasMuted = false;

		OBSSource forAction() const
		{
			auto source = OBSGetStrongRef(weak);
			return source && !obs_source_removed(source) ? source : OBSSource{};
		}

		void setLevel(int value)
		{
			auto source = forAction();
			if (!source) {
				return;
			}
			if (personalMusic) {
				PersonalMusic::setVolumeDb(value);
				percentage->setText(QStringLiteral("%1 dB").arg(value));
				return;
			}
			const float level = float(value) / 100.f;
			if (obs_source_get_volume(source) != level) {
				obs_source_set_volume(source, level);
				changed();
			}
			percentage->setText(QString::number(value) + "%");
		}

	public:
		Row(obs_source_t *source, QWidget *parent, bool music, std::function<void()> onChange)
			: QWidget(parent),
			  weak(OBSGetWeakRef(source)),
			  changed(std::move(onChange)),
			  personalMusic(music)
		{
			setObjectName("tcMixRow");
			auto *line = new QHBoxLayout(this);
			line->setContentsMargins(8, 3, 8, 3);
			line->setSpacing(6);
			name = new QLabel(this);
			name->setTextFormat(Qt::PlainText);
			name->setMinimumWidth(70);
			name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
			line->addWidget(name, 3);

			// OBS owns the audio-thread callback, channel layout, peak decay and detach logic.
			meter = new VolumeMeter(this, source);
			meter->setObjectName("tcMixSignal");
			meter->setVertical(false);
			meter->setMinimumWidth(55);
			line->addWidget(meter, 2);

			volume = new AbsoluteSlider(Qt::Horizontal, this);
			volume->setObjectName("tcMixVolume");
			volume->setRange(personalMusic ? -60 : 0, personalMusic ? 0 : 100);
			volume->setPageStep(personalMusic ? 3 : 10);
			volume->setMinimumWidth(70);
			volume->setFocusPolicy(Qt::StrongFocus);
			meter->setFocusProxy(volume);
			line->addWidget(volume, 3);

			percentage = new QLabel(this);
			percentage->setObjectName("tcMixPercent");
			percentage->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
			percentage->setMinimumWidth(personalMusic ? 52 : 43);
			line->addWidget(percentage);
			program = new QCheckBox("Programa",this);
			monitor = new QCheckBox("Oír",this);
			program->setObjectName("tcToProgram");
			monitor->setObjectName("tcToMonitor");
			line->addWidget(program);
			line->addWidget(monitor);
			for (auto *box : {program,monitor}) {
				box->setStyleSheet("QCheckBox{color:#302e42;font-size:12px;spacing:3px;}");
				connect(box,&QCheckBox::clicked,this,[this]{
					if(auto s=forAction()){
						tcwin::setRoute(s,program->isChecked(),monitor->isChecked());
						refresh(s);
					}
				});
			}
			mute = new QPushButton(this);
			mute->setObjectName("tcMixMute");
			mute->setMinimumWidth(78);
			mute->setCursor(Qt::PointingHandCursor);
			line->addWidget(mute);

			connect(volume, &QSlider::valueChanged, this, [this](int value) { setLevel(value); });
			// A deliberate click at 100% can also return a previously boosted input to unity.
			connect(volume, &QSlider::sliderReleased, this, [this] { setLevel(volume->value()); });
			connect(mute, &QPushButton::clicked, this, [this] {
				if (auto current = forAction()) {
					const bool muted = !obs_source_muted(current);
					if (personalMusic) {
						PersonalMusic::setMuted(muted);
					} else {
						obs_source_set_muted(current, muted);
						changed();
					}
					refresh(current);
				}
			});
			refresh(source);
		}

		bool represents(obs_source_t *source) const { return OBSGetStrongRef(weak).Get() == source; }

		void refresh(obs_source_t *source)
		{
			const QString nextName = QString::fromUtf8(obs_source_get_name(source));
			const bool renamed = nextName != label;
			if (renamed) {
				label = nextName;
				name->setText(label);
				name->setToolTip(label.toHtmlEscaped());
				volume->setAccessibleName(QStringLiteral("Volumen de ") + label);
				volume->setToolTip(volume->accessibleName().toHtmlEscaped());
				if (meter) {
					meter->setAccessibleName(QStringLiteral("Nivel de ") + label);
				}
			}
			const auto listening=obs_source_get_monitoring_type(source);
			const bool toProgram=(obs_source_get_audio_mixers(source)&1u) && listening!=OBS_MONITORING_TYPE_MONITOR_ONLY;
			program->setChecked(toProgram);
			program->setAccessibleName("Enviar a Programa · "+label);
			program->setToolTip("Incluir en la pista 1 de Programa. Las demás pistas no cambian.");
			monitor->setChecked(listening!=OBS_MONITORING_TYPE_NONE);
			monitor->setAccessibleName("Escuchar en mi equipo · "+label);
			monitor->setEnabled(tcwin::localMonitor(source) || monitor->isChecked());
			monitor->setToolTip(monitor->isEnabled()?"Escuchar por el dispositivo elegido en Salidas.":"Activa Con audífonos para oír tu voz. El sonido de aplicaciones ya sale por Windows.");
			const bool muted = obs_source_muted(source);
			if (renamed || muted != wasMuted || mute->text().isEmpty()) {
				wasMuted = muted;
				mute->setText(muted ? QStringLiteral("Activar audio") : QStringLiteral("Silenciar"));
				mute->setAccessibleName(
					(muted ? QStringLiteral("Activar audio de ") : QStringLiteral("Silenciar ")) +
					label);
				mute->setToolTip(mute->accessibleName().toHtmlEscaped());
				if (meter) {
					meter->setMuted(muted);
				}
			}
			const float level = obs_source_get_volume(source);
			if (!volume->isSliderDown() && std::isfinite(level) && level >= 0.f) {
				// Native inputs may already have gain above unity. Display it, without rewriting it.
				QSignalBlocker quiet(volume);
				if (personalMusic) {
					const int db = int(std::lround(20. * std::log10(std::clamp(level, .001f, 1.f))));
					volume->setValue(db);
					percentage->setText(QStringLiteral("%1 dB").arg(db));
				} else {
					volume->setValue(int(std::lround(std::min(level, 1.f) * 100.f)));
					percentage->setText(QString::number(double(level) * 100., 'f', 0) + "%");
				}
			}
		}
	};

	QHash<QString, Row *> rows;
	QScrollArea *scroll;
	QWidget *list;
	QVBoxLayout *lines;
	QLabel *empty;
	QTimer saveTimer;

public:
	explicit QuickMixer(QWidget *parent = nullptr) : QWidget(parent)
	{
		setObjectName("tcQuickMixer");
		auto *outer = new QVBoxLayout(this);
		outer->setContentsMargins(0, 0, 0, 0);
		outer->setSpacing(0);
		empty = new QLabel(QStringLiteral("Añade un micrófono o un archivo con audio para ver sus controles."),
				   this);
		empty->setObjectName("tcMixEmpty");
		empty->setWordWrap(true);
		outer->addWidget(empty);
		scroll = new QScrollArea(this);
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setWidgetResizable(true);
		scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		list = new QWidget(scroll);
		list->setObjectName("tcMixList");
		lines = new QVBoxLayout(list);
		lines->setContentsMargins(0, 0, 0, 0);
		lines->setSpacing(1);
		lines->setAlignment(Qt::AlignTop);
		scroll->setWidget(list);
		outer->addWidget(scroll);
		scroll->hide();
		saveTimer.setSingleShot(true);
		saveTimer.setInterval(250);
		connect(&saveTimer, &QTimer::timeout, this, [] { obs_frontend_save(); });
		setStyleSheet(QStringLiteral(R"(
QWidget#tcQuickMixer, QWidget#tcMixList { background:#e4e2eb; }
QWidget#tcMixRow { background:#faf9fc; }
QWidget#tcMixRow QLabel, QLabel#tcMixEmpty { color:#333746; background:transparent; font-size:12px; }
QLabel#tcMixEmpty { padding:7px 10px; }
QLabel#tcMixPercent { color:#595b6c; }
QPushButton#tcMixMute { background:#ffffff; color:#4b415f; border:1px solid #d8d4e6; border-radius:5px; padding:4px 8px; font-size:11px; }
QPushButton#tcMixMute:hover { background:#eeebf9; border-color:#aa9dc9; }
QPushButton#tcMixMute:focus, QSlider#tcMixVolume:focus { border:1px solid #7866b7; }
QSlider#tcMixVolume::groove:horizontal { height:4px; background:#dbd8e6; border-radius:2px; }
QSlider#tcMixVolume::sub-page:horizontal { background:#7460b2; border-radius:2px; }
QSlider#tcMixVolume::handle:horizontal { background:#6654a5; border:1px solid white; width:12px; margin:-4px 0; border-radius:6px; }
)"));
		hide();
	}

	void sync(const std::vector<OBSSource> &sources, obs_source_t *personalMusic = nullptr)
	{
		QSet<QString> seen;
		int position = 0;
		for (const auto &source : sources) {
			if (!source || obs_source_removed(source) ||
			    !(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)) {
				continue;
			}
			const QString id = QString::fromUtf8(obs_source_get_uuid(source));
			if (id.isEmpty() || seen.contains(id)) {
				continue;
			}
			seen.insert(id);
			auto *row = rows.value(id);
			if (row && !row->represents(source)) {
				delete row;
				row = nullptr;
			}
			if (!row) {
				row = new Row(source, list, source.Get() == personalMusic, [this] { saveTimer.start(); });
				rows.insert(id, row);
			} else {
				row->refresh(source);
			}
			if (lines->indexOf(row) != position) {
				lines->removeWidget(row);
				lines->insertWidget(position, row);
			}
			++position;
		}
		for (auto it = rows.begin(); it != rows.end();) {
			if (seen.contains(it.key())) {
				++it;
			} else {
				delete it.value();
				it = rows.erase(it);
			}
		}
		scroll->setVisible(position > 0);
		empty->setVisible(position == 0);
		if (position) {
			const int rowHeight = lines->itemAt(0)->widget()->sizeHint().height() + lines->spacing();
			scroll->setFixedHeight(std::min(position, 3) * std::max(30, rowHeight));
		}
	}

	void clear()
	{
		if (saveTimer.isActive()) {
			saveTimer.stop();
			obs_frontend_save();
		}
		qDeleteAll(rows);
		rows.clear();
		scroll->hide();
		empty->show();
	}
};
} // namespace tchurch
