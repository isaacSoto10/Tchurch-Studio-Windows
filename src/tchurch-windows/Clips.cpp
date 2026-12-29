// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "../tchurch-home/Home.hpp"
#include <obs-frontend-api.h>
#include <QDialog>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QFileDialog>
#include <QFileInfo>
#include <QTimeEdit>
#include <QSlider>
#include <QTimer>
#include <QCheckBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QUuid>
#include <QProgressDialog>
#include <QComboBox>
#include <QMessageBox>
#include <QProcess>
#include <QDesktopServices>
#include <QLabel>
#include <QCryptographicHash>
#include <QTime>
#include <QDateTime>
#include <algorithm>

namespace {
QString timing(const QString &path)
{
	const auto file = QFileInfo(path).absoluteFilePath().toCaseFolded();
	return "clips/" +
	       QString::fromLatin1(QCryptographicHash::hash(file.toUtf8(), QCryptographicHash::Sha256).toHex());
}
QString recorded()
{
	char *raw = obs_frontend_get_last_recording();
	const auto path = QString::fromUtf8(raw ? raw : "");
	bfree(raw);
	return path;
}
} // namespace
void tcwin::markClip()
{
	if (!obs_frontend_recording_active()) {
		note("Primero inicia una grabación de ensayo para marcar un clip.");
		return;
	}
	OBSOutputAutoRelease output = obs_frontend_get_recording_output();
	obs_video_info video{};
	const auto path = recorded();
	if (!output || path.isEmpty() || !obs_get_video_info(&video) || video.fps_num == 0) {
		note("Espera a que arranque la grabación.");
		return;
	}
	const auto seconds =
		qMax<qint64>(0, qint64(obs_output_get_total_frames(output)) * video.fps_den / video.fps_num);
	auto settings = prefs();
	auto list = settings.value(timing(path)).toStringList();
	if (!list.contains(QString::number(seconds))) {
		list.append(QString::number(seconds));
		settings.setValue(timing(path), list);
		obs_frontend_recording_add_chapter("Momento");
	}
	note("Marca guardada · " + QTime(0, 0).addSecs(int(seconds)).toString("hh:mm:ss"));
}

extern "C" void tchurch_open_clips(const char *path)
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const QString file =
		path && *path
			? QString::fromUtf8(path)
			: QFileDialog::getOpenFileName(main, "Crear un clip",
						       QStandardPaths::writableLocation(QStandardPaths::MoviesLocation),
						       "Videos (*.mkv *.mp4 *.mov *.webm *.m4v *.flv *.ts)");
	if (file.isEmpty()) {
		return;
	}
	if (obs_frontend_recording_active() && QFileInfo(file) == QFileInfo(recorded())) {
		QMessageBox::information(
			main, "Clips",
			"Termina la grabación antes de cortarla. Puedes marcar momentos desde el Productor.");
		return;
	}
	QDialog d(main);
	d.setWindowTitle("Clips · Tchurch Studio");
	d.setMinimumWidth(520);
	auto *l = new QFormLayout(&d);
	auto *name = new QLabel(QFileInfo(file).fileName());
	name->setTextFormat(Qt::PlainText);
	name->setWordWrap(true);
	l->addRow(name);
	auto *open = new QPushButton("Ver grabación original");
	QObject::connect(open, &QPushButton::clicked, &d,
			 [file] { tchurch_preview_recording(file.toUtf8().constData()); });
	l->addRow(open);
	auto *marks = new QComboBox;
	marks->addItem("Elegir a mano", -1);
	for (const auto &m : tcwin::prefs().value(timing(file)).toStringList()) {
		marks->addItem("Momento · " + QTime(0, 0).addSecs(m.toInt()).toString("hh:mm:ss"), m.toInt());
	}
	if (marks->count() > 1) {
		l->addRow("Marcas", marks);
	} else {
		delete marks;
		marks = nullptr;
	}
	const auto zero = QTime(0, 0);
	auto *start = new QTimeEdit(zero);
	auto *end = new QTimeEdit(zero.addSecs(30));
	for (auto *field : {start, end}) {
		field->setDisplayFormat("HH:mm:ss");
	}
	l->addRow("Desde", start);
	l->addRow("Hasta", end);
	if (marks) {
		QObject::connect(marks, &QComboBox::currentIndexChanged, &d, [=](int i) {
			const auto m = marks->itemData(i).toInt();
			if (m < 0) {
				return;
			}
			start->setTime(zero.addSecs(std::max(0, m - 25)));
			end->setTime(zero.addSecs(std::min(86399, m + 10)));
		});
		marks->setCurrentIndex(marks->count() - 1);
	}
	auto *format = new QComboBox;
	format->addItems({"MP4 · Tamaño original hasta 1080p", "MP4 · Vertical 9:16", "MKV · Copia rápida"});
	l->addRow("Exportar", format);
	auto *preview = new QLabel("Preparando vista…");
	preview->setAlignment(Qt::AlignCenter);
	preview->setFixedHeight(200);
	preview->setStyleSheet("QLabel{background:#101119;color:#c9c7da;border-radius:8px}");
	l->addRow(preview);
	auto *focus = new QSlider(Qt::Horizontal);
	focus->setRange(0, 100);
	focus->setValue(50);
	focus->setAccessibleName("Mover encuadre horizontalmente");
	l->addRow("Encuadre", focus);
	auto *suggest = new QCheckBox("Sugerir encuadre según el rostro más visible");
	suggest->setChecked(true);
	l->addRow(suggest);
	auto *msg = new QLabel;
	QTemporaryDir scratch;
	QPointer<QProcess> analyzing;
	QPixmap sample;
	int suggestion = -1;
	auto paint = [&] {
		if (sample.isNull()) {
			return;
		}
		auto p = sample.scaled(450, 196, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		if (format->currentIndex() == 1) {
			QPainter pen(&p);
			int width = std::min(p.width(), p.height() * 9 / 16);
			int height = std::min(p.height(), p.width() * 16 / 9);
			const int x =
				std::clamp(int(p.width() * focus->value() / 100 - width / 2), 0, p.width() - width);
			QRect selected(x, (p.height() - height) / 2, width, height);
			QPainterPath shade;
			shade.addRect(p.rect());
			shade.addRect(selected);
			pen.fillPath(shade, QColor(3, 4, 11, 165));
			pen.setPen(QPen(QColor("#afa2ff"), 2));
			pen.drawRect(selected.adjusted(1, 1, -1, -1));
		}
		preview->setPixmap(p);
	};
	auto formatChange = [&] {
		const bool vertical = format->currentIndex() == 1;
		focus->setEnabled(vertical);
		suggest->setEnabled(vertical);
		msg->setText(
			format->currentIndex() == 2
				? "Copia sin recomprimir desde el fotograma clave anterior. Conserva las pistas de audio."
			: vertical
				? (suggestion < 0 ? "Elige el encuadre con el control. Se conservará durante el clip."
						  : "Ajusta el encuadre sugerido. Se conservará durante el clip.")
				: "Crea un MP4 con la imagen y el audio principal. Se conserva la grabación original.");
		paint();
	};
	auto readSample = [&] {
		if (!scratch.isValid()) {
			return;
		}
		if (analyzing) {
			analyzing->disconnect(&d);
			analyzing->kill();
			analyzing->deleteLater();
		}
		auto *job = new QProcess(&d);
		analyzing = job;
		auto previewFile = scratch.filePath(QUuid::createUuid().toString(QUuid::Id128) + ".png");
		QObject::connect(job, &QProcess::finished, &d, [&, job, previewFile](int code, QProcess::ExitStatus) {
			job->deleteLater();
			if (job != analyzing) {
				return;
			}
			analyzing = nullptr;
			auto data = QJsonDocument::fromJson(job->readAllStandardOutput()).object();
			sample = QPixmap(previewFile);
			QFile::remove(previewFile);
			if (code || sample.isNull()) {
				preview->setText("Sin imagen en ese momento.");
				return;
			}
			suggestion = data["centro"].toInt(-1);
			const auto duration = data["ms"].toInteger();
			if (duration > 0 && duration < 86400000 && zero.msecsTo(end->time()) > duration) {
				end->setTime(zero.addMSecs(int(duration)));
			}
			if (suggest->isChecked()) {
				QSignalBlocker quiet(focus);
				focus->setValue(suggestion < 0 ? 50 : suggestion);
			}
			formatChange();
		});
		job->start(QCoreApplication::applicationDirPath() + "/PrepararMedio.exe",
			   {file, previewFile, "frame", QString::number(zero.msecsTo(start->time()))});
		QTimer::singleShot(14000, job, [job] {
			if (job->state() != QProcess::NotRunning) {
				job->kill();
			}
		});
	};
	QTimer debounce;
	debounce.setSingleShot(true);
	debounce.setInterval(320);
	QObject::connect(&debounce, &QTimer::timeout, &d, readSample);
	QObject::connect(start, &QTimeEdit::timeChanged, &d, [&] { debounce.start(); });
	QObject::connect(format, &QComboBox::currentIndexChanged, &d, formatChange);
	QObject::connect(focus, &QSlider::valueChanged, &d, [&] {
		suggest->setChecked(false);
		paint();
	});
	QObject::connect(suggest, &QCheckBox::toggled, &d, [&](bool checked) {
		if (checked) {
			QSignalBlocker quiet(focus);
			focus->setValue(suggestion < 0 ? 50 : suggestion);
			paint();
		}
	});
	formatChange();
	debounce.start();
	msg->setWordWrap(true);
	l->addRow(msg);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Save)->setText("Exportar clip…");
	buttons->button(QDialogButtonBox::Cancel)->setText("Cerrar");
	l->addRow(buttons);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
		const auto a = zero.msecsTo(start->time()), b = zero.msecsTo(end->time());
		if (b <= a) {
			msg->setText("El final debe quedar después del inicio.");
			return;
		}
		bool copy = format->currentIndex() == 2;
		auto extension = copy ? QStringLiteral(".mkv") : QStringLiteral(".mp4");
		const auto suggested = QFileInfo(file).absolutePath() + "/" + QFileInfo(file).completeBaseName() +
				       " - clip " + start->time().toString("hhmmss") + extension;
		auto destination = QFileDialog::getSaveFileName(&d, "Guardar clip", suggested,
								copy ? "Video Matroska (*.mkv)" : "Video MP4 (*.mp4)");
		if (destination.isEmpty()) {
			return;
		}
		if (!destination.endsWith(extension, Qt::CaseInsensitive)) {
			destination += extension;
		}
		if (QFileInfo::exists(destination)) {
			msg->setText("Usa un nombre nuevo para conservar el archivo existente.");
			return;
		}
		QProgressDialog wait("Guardando clip…", "Cancelar", 0, 0, &d);
		wait.setWindowModality(Qt::WindowModal);
		wait.setMinimumDuration(0);
		QProcess worker;
		QObject::connect(&wait, &QProgressDialog::canceled, &worker, &QProcess::kill);
		QObject::connect(&worker, &QProcess::finished, &wait, &QDialog::accept);
		QObject::connect(&worker, &QProcess::errorOccurred, &wait, &QDialog::reject);
		QStringList args{file, destination, copy ? "clip" : "encode", QString::number(a), QString::number(b)};
		if (!copy) {
			args << QString::number(format->currentIndex() == 1 ? focus->value() : -1);
		}
		worker.start(QCoreApplication::applicationDirPath() + "/PrepararMedio.exe", args);
		wait.exec();
		if (worker.state() != QProcess::NotRunning) {
			worker.kill();
			worker.waitForFinished(3000);
		}
		if (worker.exitStatus() != QProcess::NormalExit || worker.exitCode() != 0 ||
		    !QFileInfo::exists(destination)) {
			msg->setText("No se pudo recortar ese intervalo. Comprueba el formato y los tiempos.");
			return;
		}
		QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(destination).absolutePath()));
		d.accept();
	});
	d.exec();
}
