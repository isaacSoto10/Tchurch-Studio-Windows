// SPDX-License-Identifier: GPL-2.0-or-later
// Compiled separately. This module is never packaged with the application.
#include <obs-module.h>
#include <obs-frontend-api.h>
#include <obs.hpp>
#include <QApplication>
#include <QFileInfo>
#include <QDir>
#include <QDialog>
#include <QTimer>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QMainWindow>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QPushButton>
#include <QToolButton>
#include <QLabel>
#include <QSslSocket>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QImage>
#include <mutex>
#include <atomic>
#include <QUrl>
#include <QStandardPaths>
#include "productor/Direccion.hpp"
OBS_DECLARE_MODULE()
namespace {
QString testPath;
QPointer<QMainWindow> window;
QString file(const char *name)
{
	return QDir(testPath).filePath(name);
}

void write(const QString &line)
{
	QFile f(file("checks.txt"));
	if (f.open(QIODevice::WriteOnly | QIODevice::Append)) {
		f.write(line.toUtf8() + "\n");
	}
}
void finish(bool ok, const QString &details)
{
	write((ok ? "PASS " : "FAIL ") + details);
	if (obs_frontend_recording_active()) {
		obs_frontend_recording_stop();
	}
	QTimer::singleShot(500, window, [] {
		if (window) {
			window->close();
		}
	});
}
void verifyRecord()
{
	if (obs_frontend_recording_active()) {
		return finish(false, "La grabación no se detuvo");
	}
	char *path = obs_frontend_get_last_recording();
	QString rec = QString::fromUtf8(path ? path : "");
	bfree(path);
	if (!QFileInfo::exists(rec) || QFileInfo(rec).size() < 1024) {
		return finish(false, "No se pudo comprobar el archivo grabado");
	}
	if (!QFile::copy(rec, file("ensayo.mkv"))) {
		return finish(false, "No se pudo copiar la grabación de prueba");
	}
	if (obs_frontend_streaming_active() || obs_frontend_virtualcam_active()) {
		return finish(false, "Salida no solicitada");
	}
	finish(true, "Estudio operativo, ensayo guardado y emisión apagada");
}
void stop()
{
	if (!obs_frontend_recording_active()) {
		return finish(false, "No se inició la grabación");
	}
	obs_frontend_recording_stop();
	QTimer::singleShot(4500, window, verifyRecord);
}
void inspect(int tries)
{
	static bool advanced = false;
	auto *tray = window->findChild<QWidget *>("tcArchivosListos");
	const auto tiles = tray ? tray->findChildren<QPushButton *>("tcVistaMedio") : QList<QPushButton *>{};
	const auto manifest = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
			      "/Tchurch Studio Broadcast/Musica/playlist.json";
	QFile tracks(manifest);
	const bool music = tracks.open(QIODevice::ReadOnly) &&
			   QJsonDocument::fromJson(tracks.readAll()).object()["tracks"].toArray().size() == 1;
	const bool ready = tiles.size() == 2 && tiles[0]->isEnabled() && tiles[1]->isEnabled() &&
			   !tiles[0]->accessibleName().startsWith("Reintentar") &&
			   !tiles[1]->accessibleName().startsWith("Reintentar") &&
			   tiles[1]->toolTip().contains(advanced ? "2 de 2" : "1 de 2");
	if ((!ready || !music) && tries > 0) {
		QTimer::singleShot(500, window, [tries] { inspect(tries - 1); });
		return;
	}
	window->grab().save(file("studio.png"));
	if (!ready || !music) {
		return finish(false, QString("Fila %1 / Música %2").arg(tiles.size()).arg(music));
	}
	if (!advanced) {
		auto *tile = tiles[1]->parentWidget();
		for (auto *button : tile->findChildren<QAbstractButton *>()) {
			if (button->accessibleName() == "Siguiente diapositiva" && button->isEnabled()) {
				advanced = true;
				button->click();
				QTimer::singleShot(600, window, [] { inspect(32); });
				return;
			}
		}
		return finish(false, "No se puede avanzar la presentación");
	}
	if (tiles[1]->parentWidget()->property("onStage").toBool()) {
		return finish(false, "La diapositiva pasó a Programa sin una orden");
	}
	write("PASS Pasar a la segunda página fuera de Programa");
	write("PASS Bandeja de foto y PDF separada de Música");
	QToolButton *musicButton = nullptr;
	for (auto *b : window->findChildren<QToolButton *>("tcRailButton")) {
		if (b->text() == "Música") {
			musicButton = b;
		}
	}
	if (!musicButton || !musicButton->menu()) {
		return finish(false, "Botón de Música");
	}
	auto *menu = musicButton->menu();
	menu->popup(window->mapToGlobal(QPoint(260, 120)));
	auto *trackList = menu->findChild<QListWidget *>("tcTrackList");
	if (!trackList || trackList->count() != 1) {
		menu->hide();
		return finish(false, "La biblioteca de música no cargó el audio");
	}
	menu->grab().save(file("musica.png"));
	menu->hide();
	write("PASS Selector de música");
	tiles[0]->click();
	if (!tiles[0]->parentWidget()->property("onStage").toBool()) {
		return finish(false, "La foto no pasó a Programa");
	}
	QTimer::singleShot(1250, window, [] {
		window->grab().save(file("foto-estudio.png"));
		if (obs_frontend_streaming_active()) {
			return finish(false, "Emisión activa");
		}
		obs_frontend_recording_start();
		QTimer::singleShot(5200, window, stop);
	});
}
void desk()
{
	auto *strip = window->findChild<QWidget *>("tcSourceStrip");
	if (!strip || !window->findChild<QToolButton *>("tcAddTile") ||
	    !window->findChild<QWidget *>("tcStageHeader")) {
		return finish(false, "Faltan controles de la mesa guiada");
	}
	write("PASS Inicio y mesa de producción");
	if (!QSslSocket::supportsSsl()) {
		return finish(false, "No se cargó el cifrado de red");
	}
	write("PASS Conexión segura de Windows disponible");
	auto *producer = window->findChild<QPushButton *>("tcProducer");
	if (!producer) {
		return finish(false, "Falta el Productor");
	}
	producer->click();
	auto *command = window->findChild<QLineEdit *>("tcCommand");
	if (!command || !command->isVisible()) {
		return finish(false, "El panel del Productor no abrió");
	}
	command->setText("Juan 3:16");
	QMetaObject::invokeMethod(command, "returnPressed", Qt::DirectConnection);
	window->grab().save(file("productor.png"));
	auto *clear = window->findChild<QPushButton *>("tcRemoveGraphic");
	if (!clear) {
		return finish(false, "Faltan los controles de gráficos");
	}
	clear->click();
	producer->click();
	write("PASS Productor IA y control de gráficos");
	auto *audio = window->findChild<QToolButton *>("tcMixer");
	if (!audio) {
		return finish(false, "Sin botón de audio");
	}
	audio->click();
	auto *speakers = window->findChild<QPushButton *>("tcSinAudifonos");
	auto *headphones = window->findChild<QPushButton *>("tcConAudifonos");
	if (!speakers || !headphones || !speakers->isVisible()) {
		return finish(false, "Modos de audio");
	}
	headphones->click();
	speakers->click();
	if (!speakers->isChecked() || headphones->isChecked()) {
		return finish(false, "Cambio de salida de audio");
	}
	window->grab().save(file("audio.png"));
	audio->click();
	write("PASS Modos de audio");
	QToolButton *chat = nullptr;
	for (auto *b : window->findChildren<QToolButton *>("tcRailButton")) {
		if (b->text() == "Chat") {
			chat = b;
		}
	}
	if (!chat) {
		return finish(false, "Botón de chat");
	}
	chat->click();
	auto *practice = window->findChild<QPushButton *>("tcChatDemo");
	if (!practice || !practice->isVisible()) {
		return finish(false, "Chat local");
	}
	practice->click();
	auto *message = window->findChild<QPushButton *>("tcTakeMessage");
	if (!message) {
		return finish(false, "Mensajes de ensayo");
	}
	message->click();
	window->grab().save(file("chat.png"));
	message->click();
	practice->click();
	chat->click();
	write("PASS Chat de ensayo, mostrar y retirar sin envío público");
	const auto verse = productor::buscar("Juan 3:16");
	const auto voiced = productor::decidir("Leamos Juan capítulo tres versículo dieciséis");
	if (verse.texto.isEmpty() || !verse.ref.contains("RV1909")) {
		return finish(false, "Biblia local");
	}
	write("PASS Biblia local");
	write("Orden bíblica " + voiced.accion);
	QMimeData mime;
	mime.setUrls({QUrl::fromLocalFile(file("foto.png")), QUrl::fromLocalFile(file("paginas.pdf")),
		      QUrl::fromLocalFile(file("audio.wav"))});
	QDragEnterEvent enter({15, 15}, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(strip, &enter);
	if (!enter.isAccepted()) {
		return finish(false, "No aceptó arrastrar archivos");
	}
	QDropEvent drop(QPointF(15, 15), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(strip, &drop);
	if (!drop.isAccepted()) {
		return finish(false, "No aceptó soltar archivos");
	}
	QTimer::singleShot(2000, window, [] { inspect(40); });
}

// Pull the composited video, independently of the Qt window or the graphics driver.
std::mutex frameGuard;
QImage latest;
std::atomic<bool> needFrame{false};
void videoFrame(void *, video_data *frame)
{
	if (!frame || !frame->data[0] || !needFrame.exchange(false)) {
		return;
	}
	std::lock_guard<std::mutex> lock(frameGuard);
	latest = QImage(frame->data[0], 640, 360, int(frame->linesize[0]), QImage::Format_ARGB32).copy();
}
void takeFrame(const char *name, std::function<void(bool)> done)
{
	{
		std::lock_guard<std::mutex> lock(frameGuard);
		latest = QImage{};
	}
	needFrame = true;
	QTimer::singleShot(950, window, [name, done] {
		QImage image;
		{
			std::lock_guard<std::mutex> lock(frameGuard);
			image = latest;
		}
		if (image.isNull()) {
			write("No se recibió la imagen del motor.");
			return done(false);
		}
		image.save(file(name));
		int colored = 0;
		for (int y = 0; y < image.height(); ++y) {
			for (int x = 0; x < image.width(); ++x) {
				auto c = image.pixel(x, y);
				if (qRed(c) > 110 || qGreen(c) > 110 || qBlue(c) > 110) {
					colored++;
				}
			}
		}
		write(QString("Píxeles visibles · %1 · %2").arg(name).arg(colored));
		done(colored > 100);
	});
}
void checkGraphics()
{
	auto *producer = window->findChild<QPushButton *>("tcProducer");
	auto *command = window->findChild<QLineEdit *>("tcCommand");
	auto *clear = window->findChild<QPushButton *>("tcRemoveGraphic");
	if (!producer || !command || !clear) {
		return finish(false, "Controles del productor");
	}
	const video_scale_info conversion{VIDEO_FORMAT_BGRA, 640, 360, VIDEO_RANGE_FULL, VIDEO_CS_709};
	obs_add_raw_video_callback(&conversion, videoFrame, nullptr);
	producer->click();
	command->setText("Juan 3:16");
	QMetaObject::invokeMethod(command, "returnPressed", Qt::DirectConnection);
	QTimer::singleShot(4800, window, [producer, command, clear] {
		takeFrame("salida-biblia.png", [producer, command, clear](bool text) {
			command->setText("pon fuego");
			QMetaObject::invokeMethod(command, "returnPressed", Qt::DirectConnection);
			QTimer::singleShot(1500, window, [producer, clear, text] {
				takeFrame("salida-efecto.png", [producer, clear, text](bool effect) {
					clear->click();
					producer->click();
					QTimer::singleShot(900, window, [text, effect] {
						takeFrame("salida-limpia.png", [text, effect](bool visible) {
							obs_remove_raw_video_callback(videoFrame, nullptr);
							if (!text || !effect || visible) {
								return finish(false,
									      "La señal no refleja los gráficos");
							}
							write("PASS Pasaje, animación y limpieza visibles en la señal de salida");
							desk();
						});
					});
				});
			});
		});
	});
}
void start()
{
	if (!window || obs_frontend_recording_active() || obs_frontend_streaming_active() ||
	    obs_frontend_virtualcam_active()) {
		return finish(false, "No se abrió en reposo");
	}
	for (auto *widget : QApplication::topLevelWidgets()) {
		if (auto *editor = widget->findChild<QPushButton *>("homeResumeAction");
		    editor && editor->isVisible()) {
			widget->grab().save(file("inicio.png"));
			editor->click();
			break;
		}
	}
	window->showNormal();
	window->resize(1440, 960);
	window->show();
	QTimer::singleShot(1400, window, qEnvironmentVariableIsSet("TC_EXACT_PACKAGE") ? checkGraphics : desk);
}
void event(obs_frontend_event evt, void *)
{
	if (evt != OBS_FRONTEND_EVENT_FINISHED_LOADING) {
		return;
	}
	window = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	if (window) {
		QTimer::singleShot(2200, window, start);
	}
}
} // namespace
bool obs_module_load(void)
{
	if (qEnvironmentVariable("GITHUB_ACTIONS") != "true") {
		return false;
	}
	testPath = qEnvironmentVariable("TCHURCH_CI_TEST");
	if (testPath.isEmpty() || !QFileInfo::exists(file("foto.png"))) {
		return false;
	}
	write("Validando instalación en un perfil nuevo.");
	obs_frontend_add_event_callback(event, nullptr);
	return true;
}
void obs_module_unload(void)
{
	if (!testPath.isEmpty()) {
		obs_frontend_remove_event_callback(event, nullptr);
	}
}
