// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <components/AbsoluteSlider.hpp>
#include <obs-frontend-api.h>
#include <obs.hpp>

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace tchurch {

class Transport final : public QWidget {
	using SourceResolver = std::function<OBSSource()>;
	SourceResolver resolve;
	OBSWeakSource displayed;
	OBSWeakSource seeking;
	QLabel *name, *clock;
	QPushButton *play, *rewind, *forward, *restart, *mute;
	AbsoluteSlider *position, *volume;
	QCheckBox *listen;
	QTimer refreshTimer, saveTimer;

	static QString timeLabel(int64_t milliseconds)
	{
		const auto seconds = std::max<int64_t>(0, milliseconds) / 1000;
		const auto minutes = seconds / 60;
		const auto suffix = QStringLiteral("%1:%2").arg(minutes % 60, 2, 10, QChar('0'))
					    .arg(seconds % 60, 2, 10, QChar('0'));
		return minutes >= 60 ? QString::number(minutes / 60) + ':' + suffix : suffix;
	}

	static int64_t seekDuration(obs_source_t *source, obs_media_state state)
	{
		if (state != OBS_MEDIA_STATE_PLAYING && state != OBS_MEDIA_STATE_PAUSED) {
			return 0;
		}
		const char *kind = obs_source_get_unversioned_id(source);
		if (qstrcmp(kind, "ffmpeg_source") == 0) {
			OBSDataAutoRelease settings = obs_source_get_settings(source);
			if (!obs_data_get_bool(settings, "is_local_file") &&
			    !obs_data_get_bool(settings, "seekable")) {
				return 0;
			}
		}
		return std::max<int64_t>(0, obs_source_media_get_duration(source));
	}

	OBSSource sourceForAction()
	{
		const auto current = resolve();
		return current && current.Get() == OBSGetStrongRef(displayed).Get() ? current : OBSSource{};
	}

	void seekTo(obs_source_t *source, int64_t milliseconds)
	{
		const auto duration = seekDuration(source, obs_source_media_get_state(source));
		if (duration > 0) {
			obs_source_media_set_time(source, std::clamp<int64_t>(milliseconds, 0, duration - 1));
		}
	}

	void jump(int64_t offset)
	{
		if (const auto source = sourceForAction()) {
			seekTo(source, obs_source_media_get_time(source) + offset);
		}
	}

	void seekFromSlider(int value)
	{
		if (const auto source = sourceForAction()) {
			const auto duration = seekDuration(source, obs_source_media_get_state(source));
			seekTo(source, int64_t(std::llround(double(duration) * value / position->maximum())));
		}
	}

	QPushButton *control(QHBoxLayout *row, const QString &label, const QString &action,
			     std::function<void()> handler)
	{
		auto *button = new QPushButton(label, this);
		button->setAccessibleName(action);
		button->setToolTip(action);
		button->setCursor(Qt::PointingHandCursor);
		connect(button, &QPushButton::clicked, this, std::move(handler));
		row->addWidget(button);
		return button;
	}

public:
	explicit Transport(SourceResolver resolver, QWidget *parent = nullptr)
		: QWidget(parent), resolve(std::move(resolver))
	{
		setObjectName("tcTransport");
		auto *row = new QHBoxLayout(this);
		row->setContentsMargins(14, 5, 14, 5);
		row->setSpacing(6);
		name = new QLabel(this);
		name->setObjectName("tcTransportName");
		name->setMaximumWidth(130);
		name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		row->addWidget(name, 1);

		play = control(row, "Reproducir", "Reproducir", [this] {
			if (const auto source = sourceForAction()) {
				switch (obs_source_media_get_state(source)) {
				case OBS_MEDIA_STATE_PLAYING:
					obs_source_media_play_pause(source, true);
					break;
				case OBS_MEDIA_STATE_PAUSED:
					obs_source_media_play_pause(source, false);
					break;
				default:
					obs_source_media_restart(source);
					break;
				}
				refresh();
			}
		});
		play->setFixedWidth(81);
		rewind = control(row, "−10", "Retroceder 10 segundos", [this] { jump(-10000); });
		forward = control(row, "+10", "Adelantar 10 segundos", [this] { jump(10000); });
		restart = control(row, "↺", "Reiniciar", [this] {
			if (const auto source = sourceForAction()) {
				obs_source_media_restart(source);
				refresh();
			}
		});

		clock = new QLabel(this);
		clock->setObjectName("tcTransportTime");
		row->addWidget(clock);
		position = new AbsoluteSlider(Qt::Horizontal, this);
		position->setAccessibleName("Posición del archivo");
		position->setRange(0, 1000);
		position->setSingleStep(10);
		position->setPageStep(50);
		row->addWidget(position, 4);
		connect(position, &QSlider::sliderPressed, this, [this] { seeking = displayed; });
		connect(position, &QSlider::sliderReleased, this, [this] {
			if (OBSGetStrongRef(seeking).Get() == OBSGetStrongRef(displayed).Get()) {
				seekFromSlider(position->value());
			}
			seeking = nullptr;
		});
		connect(position, &QSlider::valueChanged, this, [this](int value) {
			if (!position->isSliderDown()) {
				seekFromSlider(value);
			}
		});

		mute = control(row, "Audio", "Silenciar archivo", [this] {
			if (const auto source = sourceForAction()) {
				obs_source_set_muted(source, !obs_source_muted(source));
				saveTimer.start();
				refresh();
			}
		});
		mute->setFixedWidth(72);
		volume = new AbsoluteSlider(Qt::Horizontal, this);
		volume->setAccessibleName("Volumen del archivo");
		volume->setRange(0, 100);
		volume->setFixedWidth(69);
		row->addWidget(volume);
		connect(volume, &QSlider::valueChanged, this, [this](int value) {
			if (const auto source = sourceForAction()) {
				obs_source_set_volume(source, float(value) / 100.f);
				saveTimer.start();
			}
		});

		listen = new QCheckBox("Escuchar", this);
		listen->setAccessibleName("Escuchar en este equipo");
		row->addWidget(listen);
		connect(listen, &QCheckBox::toggled, this, [this](bool enabled) {
			if (const auto source = sourceForAction();
			    source && obs_audio_monitoring_available() &&
			    obs_source_get_monitoring_type(source) != OBS_MONITORING_TYPE_MONITOR_ONLY) {
				obs_source_set_monitoring_type(source, enabled ? OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT
									       : OBS_MONITORING_TYPE_NONE);
				saveTimer.start();
			}
		});

		saveTimer.setSingleShot(true);
		saveTimer.setInterval(400);
		connect(&saveTimer, &QTimer::timeout, this, [] { obs_frontend_save(); });
		refreshTimer.setInterval(180);
		connect(&refreshTimer, &QTimer::timeout, this, [this] { refresh(); });
		refreshTimer.start();
		hide();
	}

	void refresh()
	{
		const auto source = resolve();
		const auto previous = OBSGetStrongRef(displayed);
		if (source.Get() != previous.Get()) {
			displayed = source ? OBSGetWeakRef(source) : OBSWeakSource{};
			seeking = nullptr;
			if (position->isSliderDown()) {
				QSignalBlocker block(position);
				position->setSliderDown(false);
			}
			const auto title = source ? QString::fromUtf8(obs_source_get_name(source)) : QString{};
			name->setToolTip(title);
			name->setAccessibleName(title);
			name->setText(name->fontMetrics().elidedText(title, Qt::ElideRight, 126));
		}
		setVisible(bool(source));
		if (!source) {
			return;
		}

		const auto state = obs_source_media_get_state(source);
		const bool loading = state == OBS_MEDIA_STATE_OPENING || state == OBS_MEDIA_STATE_BUFFERING;
		const auto playLabel = state == OBS_MEDIA_STATE_PLAYING ? "Pausar" : "Reproducir";
		play->setText(playLabel);
		play->setAccessibleName(playLabel);
		play->setToolTip(playLabel);
		play->setEnabled(!loading);
		restart->setEnabled(!loading);

		const auto total = std::max<int64_t>(0, obs_source_media_get_duration(source));
		const auto duration = seekDuration(source, state);
		const bool seekable = duration > 0;
		position->setEnabled(seekable);
		rewind->setEnabled(seekable);
		forward->setEnabled(seekable);
		const auto elapsed = std::clamp<int64_t>(obs_source_media_get_time(source), 0, total);
		auto shown = elapsed;
		if (position->isSliderDown()) {
			shown = int64_t(std::llround(double(total) * position->value() / position->maximum()));
		} else {
			QSignalBlocker block(position);
			position->setValue(total ? int(std::llround(double(elapsed) * position->maximum() / total)) : 0);
		}
		const auto time = timeLabel(shown) + QStringLiteral(" / ") + timeLabel(total);
		clock->setText(state == OBS_MEDIA_STATE_ERROR ? "Error al reproducir" :
			      loading ? "Cargando…" : total > 0 ? time : QStringLiteral("—"));
		position->setAccessibleDescription(total > 0 ? time : QString{});

		const bool audio = obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO;
		const bool isMuted = obs_source_muted(source);
		mute->setVisible(audio);
		mute->setAccessibleName(isMuted ? "Activar audio del archivo" : "Silenciar archivo");
		mute->setToolTip(mute->accessibleName());
		mute->setText(isMuted ? "Sin audio" : "Audio");
		volume->setVisible(audio);
		if (!volume->isSliderDown()) {
			QSignalBlocker block(volume);
			const int percent = int(std::lround(obs_source_get_volume(source) * 100.f));
			volume->setValue(percent);
			volume->setAccessibleDescription(QString::number(percent) + "%");
		}
		listen->setVisible(audio);
		const auto monitoring = obs_source_get_monitoring_type(source);
		const bool onlyLocal = monitoring == OBS_MONITORING_TYPE_MONITOR_ONLY;
		listen->setEnabled(obs_audio_monitoring_available() && !onlyLocal);
		listen->setToolTip(onlyLocal
					   ? "El mezclador tiene este archivo configurado solo para escucha local."
					   : "Escuchar en este equipo además de enviarlo al programa.");
		QSignalBlocker block(listen);
		listen->setChecked(monitoring != OBS_MONITORING_TYPE_NONE);
	}
};

} // namespace tchurch
