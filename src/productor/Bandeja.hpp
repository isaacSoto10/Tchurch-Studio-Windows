// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QBoxLayout>
#include <QDir>
#include <QUrl>
#include <QAction>
#include <QCheckBox>
#include <memory>
#include <algorithm>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QToolButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolTip>
#include <QMenu>
#include <QMainWindow>
#include "BibliotecaAudio.hpp"
#include "TarjetaMedio.hpp"
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include "VistaProductor.hpp"

namespace productor {

struct Elemento {
    QString ruta, clase, miniatura, detalle, error;
    int pagina = 1, paginas = 0;
    qint64 ms = 0, bytes = 0, cambio = 0;
    bool listo = false;
    bool visualFijo() const { return clase == "imagen" || clase == "diapositivas"; }
    QString usar() const { return visualFijo() ? miniatura : ruta; }
    QString nombre() const { return QFileInfo(ruta).fileName(); }
    bool vigente() const {
        const QFileInfo f(ruta);
        return listo && f.isFile() && f.isReadable() && f.size() == bytes &&
               f.lastModified().toMSecsSinceEpoch() == cambio && f.canonicalFilePath() == ruta &&
               (!visualFijo() || QFileInfo(miniatura).isFile());
    }
};
inline const QStringList &formatosFoto() {
    static const QStringList fotos{"jpg",  "jpeg", "png",  "webp", "heic", "heif",
                                   "avif", "tif",  "tiff", "gif",  "bmp"};
    return fotos;
}
inline QString tipoArchivo(const QString &ruta) {
    const auto ext = QFileInfo(ruta).suffix().toLower();
    if (formatosFoto().contains(ext))
        return "imagen";
    static const QStringList audio{"wav", "mp3", "m4a", "flac", "aac", "aiff", "aif", "caf", "opus", "ogg", "wma"};
    static const QStringList video{"mp4", "mov", "m4v", "mkv", "webm", "avi", "mpg", "mpeg", "ts", "m2ts"};
    static const QStringList slides{"pdf", "pptx", "ppt", "odp"};
    if (slides.contains(ext))
        return "diapositivas";
    if (audio.contains(ext))
        return "audio";
    return video.contains(ext) ? "video" : QString{};
}
inline QStringList archivosDe(const QMimeData *datos) {
    QStringList aceptados;
    if (!datos || !datos->hasUrls())
        return aceptados;
    for (const auto &u : datos->urls()) {
        if (!u.isLocalFile() || !u.host().isEmpty() || u.hasQuery() || u.hasFragment())
            continue;
        const QString ruta = u.toLocalFile();
        if (!ruta.contains(QChar::Null) && QDir::isAbsolutePath(ruta))
            aceptados << ruta;
    }
    return aceptados;
}

class Bandeja final : public QObject {
    struct Item : Elemento {
        QPointer<TarjetaMedio> tarjeta;
        QPixmap icono;
        QString pdf, carpeta;
        bool enMusica = false;
        bool avisar = false;
        bool dibujando = false;
    };
    using Ref = std::shared_ptr<Item>;
    using Action = std::function<void(const Elemento &, bool, bool)>;
    QPointer<QMainWindow> main;
    QPointer<QWidget> banda;
    QPointer<QToolButton> agregarBtn, musica;
    QPointer<QScrollArea> scroll;
    QPointer<QMenu> menuAnterior;
    QHBoxLayout *fila = nullptr;
    QList<Ref> items;
    Ref destacado, enProceso;
    QString worker, folder, store, grupo, conversor;
    BibliotecaAudio biblioteca;
    QTemporaryDir temporal;
    QPointer<QProcess> tarea;
    bool guardar = true;
    static constexpr int maxItems = 128;
    Action tomar;
    std::function<void()> retirar;
    std::function<void(QString)> nota;
    std::function<QString()> enPantalla;
    std::function<bool()> junto;
    QString ultimoActivo;
    int revision = 0;

    static QString duracion(qint64 ms) {
        if (ms <= 0)
            return "Tiempo variable";
        const auto s = (ms + 500) / 1000;
        return QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
    }
    void aviso(const QString &msg, QWidget *target = nullptr) {
        nota(msg);
        if (target && target->isVisible() && main && main->isActiveWindow())
            QToolTip::showText(target->mapToGlobal(QPoint(0, 0)), msg.toHtmlEscaped(), target, {}, 3000);
    }
    void persistir() {
        if (store.isEmpty() || grupo.isEmpty() || !guardar)
            return;
        QJsonArray paths;
        for (const auto &r : items)
            if (!r->enMusica)
                paths.append(r->ruta);
        QJsonObject all;
        QFile f(store);
        if (f.exists()) {
            if (!f.open(QIODevice::ReadOnly) || f.size() > 1024 * 1024) {
                nota("No pude guardar la lista de archivos.");
                return;
            }
            auto d = QJsonDocument::fromJson(f.readAll());
            if (!d.isObject())
                return;
            all = d.object();
        }
        if (paths.isEmpty())
            all.remove(grupo);
        else
            all.insert(grupo, paths);
        QSaveFile out(store);
        if (!out.open(QIODevice::WriteOnly)) {
            nota("No pude guardar la lista de archivos.");
            return;
        }
        out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        const auto bytes = QJsonDocument(all).toJson(QJsonDocument::Compact);
        if (out.write(bytes) != bytes.size() || !out.commit())
            nota("Archivos disponibles solo en esta sesión.");
    }
    bool activo(const Ref &r) const {
        return r && r->listo && !r->enMusica && !r->usar().isEmpty() && r->usar() == enPantalla();
    }
    void pintar(const Ref &r) {
        if (!r || !r->tarjeta)
            return;
        r->tarjeta->pintar(r->icono, r->clase, r->error.isEmpty() ? r->detalle : r->error, r->pagina, r->paginas,
                           r->listo, !r->error.isEmpty(), enProceso == r || r->dibujando, activo(r),
                           destacado == r);
    }
    void foco(const Ref &r) {
        if (!r || !r->tarjeta)
            return;
        const auto old = destacado;
        destacado = r;
        if (old != r)
            pintar(old);
        pintar(r);
        QTimer::singleShot(0, this, [this, r] {
            if (scroll && scroll->isVisible() && r->tarjeta && r->tarjeta->isVisible())
                scroll->ensureWidgetVisible(r->tarjeta, 10, 1);
        });
    }
    void dimension() {
        if (!banda || !fila)
            return;
        const auto n = fila->count();
        banda->setFixedSize(n * 166 + qMax(0, n - 1) * 8, 124);
        banda->setVisible(n > 0);
        if (auto *parent = banda->parentWidget())
            parent->updateGeometry();
    }
    void descartar(const Ref &r) {
        if (!r || !items.contains(r))
            return;
        if (activo(r)) {
            nota("Retira primero la tarjeta de Programa.");
            return;
        }
        if (r == enProceso)
            abortar();
        if (r->tarjeta) {
            fila->removeWidget(r->tarjeta);
            r->tarjeta->hide();
            r->tarjeta->deleteLater();
            r->tarjeta = nullptr;
        }
        if (destacado == r)
            destacado.reset();
        items.removeOne(r);
        persistir();
        dimension();
        siguiente();
    }
    void usar(const Ref &r, bool camara, bool alternar) {
        if (!items.contains(r) || enProceso == r || r->dibujando)
            return;
        if (!r->error.isEmpty()) {
            if (!QFileInfo(r->ruta).isFile()) {
                aviso("No encuentro el archivo original. Suéltalo de nuevo.", r->tarjeta);
                return;
            }
            r->error.clear();
            r->listo = false;
            r->pdf.clear();
            r->pagina = 1;
            r->paginas = 0;
            siguiente();
            return;
        }
        if (!r->listo)
            return;
        if (alternar && activo(r)) {
            retirar();
            sincronizar();
            return;
        }
        if (!r->vigente()) {
            r->listo = false;
            r->error = "Archivo movido o modificado.";
            pintar(r);
            aviso("Revisa el archivo y pulsa Reintentar.", r->tarjeta);
            return;
        }
        if (r->tarjeta)
            foco(r);
        tomar(*r, camara, false);
        sincronizar();
    }
    void mover(const Ref &r, int dir) {
        auto desde = items.indexOf(r), hasta = desde + dir;
        while (hasta >= 0 && hasta < items.size() && !items[hasta]->tarjeta)
            hasta += dir;
        if (desde < 0 || hasta < 0 || hasta >= items.size() || !r->tarjeta)
            return;
        const int to = fila->indexOf(items[hasta]->tarjeta);
        items.move(desde, hasta);
        fila->removeWidget(r->tarjeta);
        fila->insertWidget(to, r->tarjeta);
        persistir();
        foco(r);
    }
    void crearTarjeta(const Ref &r) {
        if (!banda || !fila || r->tarjeta || r->clase == "audio")
            return;
        auto *card = new TarjetaMedio(r->nombre(), banda);
        r->tarjeta = card;
        fila->addWidget(card);
        card->cambiar = [this, r] { usar(r, false, true); };
        card->quitar = [this, r] { descartar(r); };
        card->pagina = [this, r](int paso) { cambiarPagina(r, paso); };
        card->prepararMenu = [this, r](QMenu *menu) {
            if (!items.contains(r))
                return;
            if (!r->error.isEmpty()) {
                menu->addAction("Reintentar", this, [this, r] { usar(r, false, false); });
            } else if (r->listo) {
                menu->addAction("Mostrar con cámara", this, [this, r] { usar(r, true, false); });
                if (activo(r))
                    menu->addAction("Volver a Solo", this, [this, r] { usar(r, false, true); });
                else
                    menu->addAction("Pantalla completa", this, [this, r] { usar(r, false, false); });
                menu->addSeparator();
                if (r->paginas > 1) {
                    auto *ir = menu->addMenu("Ir a diapositiva");
                    for (int i = 1; i <= r->paginas && i <= 500; i++) {
                        auto *accion = ir->addAction(QString::number(i), this,
                                                     [this, r, i] { cambiarPagina(r, i - r->pagina); });
                        accion->setCheckable(true);
                        accion->setChecked(i == r->pagina);
                    }
                }
                const auto idx = fila->indexOf(r->tarjeta);
                menu->addAction("Mover a la izquierda", this, [this, r] { mover(r, -1); })->setEnabled(idx > 0);
                menu->addAction("Mover a la derecha", this, [this, r] { mover(r, 1); })
                    ->setEnabled(idx >= 0 && idx < fila->count() - 1);
            }
            menu->addAction("Quitar de la fila", this, [this, r] { descartar(r); })->setEnabled(!activo(r));
        };
        pintar(r);
        card->show();
        dimension();
    }
    void menuMusica() {
        if (!musica || !musica->menu() || grupo.isEmpty())
            return;
        auto *menu = musica->menu();
        const auto importados = biblioteca.importados(grupo);
        const auto canal = grupo;
        if (menuAnterior)
            menuAnterior->deleteLater();
        const auto prev = menu->actions();
        // Keep the studio's own actions. Reorder the existing QAction objects, not the tracks
        // in the user's file. The studio continues to own playback, volume and selection.
        QSet<QString> nombres;
        for (auto item : importados)
            nombres.insert(item.toObject()["title"].toString());
        if (!nombres.isEmpty()) {
            QAction *antes = nullptr;
            for (auto *a : prev)
                if (a->isCheckable() && !nombres.contains(a->text())) {
                    antes = a;
                    break;
                }
            if (antes) {
                bool agregado = false;
                for (auto *a : prev)
                    if (a->isCheckable() && nombres.contains(a->text())) {
                        menu->insertAction(antes, a);
                        agregado = true;
                    }
                if (agregado)
                    menu->insertSeparator(antes);
            }
        }
        menu->addSeparator();
        menu->addAction("Añadir audios…", this, [this] { abrir(true); });
        if (importados.isEmpty())
            return;
        auto *quitar = menu->addMenu("Retirar de Música");
        menuAnterior = quitar;
        for (const auto &e : importados) {
            const auto data = e.toObject();
            const auto ruta = data.value("path").toString();
            quitar->addAction(data.value("title").toString(), this, [this, canal, ruta] {
                if (canal != grupo)
                    return;
                const auto error = biblioteca.retirar(grupo, ruta);
                if (error.isEmpty()) {
                    for (qsizetype i = items.size(); i > 0; --i)
                        if (items[i - 1]->enMusica && items[i - 1]->ruta == ruta) {
                            items.removeAt(i - 1);
                            break;
                        }
                }
                aviso(error.isEmpty() ? "Pista retirada. El archivo original se conserva." : error, musica);
            });
        }
    }
    void acomodar() {
        if (!main)
            return;
        auto *strip = main->findChild<QWidget *>("tcSourceStrip");
        auto *layout = strip ? qobject_cast<QHBoxLayout *>(strip->layout()) : nullptr;
        if (!layout)
            return;
        scroll = main->findChild<QScrollArea *>("tcTrayScroll");
        if (!banda) {
            banda = new QWidget(strip);
            banda->setObjectName("tcArchivosListos");
            fila = new QHBoxLayout(banda);
            fila->setSpacing(8);
            fila->setContentsMargins(0, 0, 0, 0);
            layout->insertWidget(1, banda);
            dimension();
            for (const auto &r : items)
                crearTarjeta(r);
        }
        auto escuchar = [this](QWidget *w) {
            if (w) {
                w->setAcceptDrops(true);
                w->installEventFilter(this);
            }
        };
        escuchar(strip);
        escuchar(banda);
        if (scroll)
            escuchar(scroll->viewport());
        if (!agregarBtn) {
            agregarBtn = strip->findChild<QToolButton *>("tcAddTile");
            if (agregarBtn) {
                escuchar(agregarBtn);
                agregarBtn->setFixedSize(103, 102);
                agregarBtn->setText("Añadir\no soltar");
                agregarBtn->setAccessibleName("Añadir o soltar medios");
                agregarBtn->setToolTip(
                    "Suelta videos, imágenes, diapositivas y audios en esta fila. El audio va a Música.");
                if (auto *menu = agregarBtn->menu()) {
                    auto *action = new QAction("Videos, imágenes, diapositivas y audios…", menu);
                    connect(action, &QAction::triggered, this, [this] { abrir(); });
                    const auto antes = menu->actions().value(0);
                    menu->insertAction(antes, action);
                    menu->insertSeparator(antes);
                }
            }
        }
        if (!musica) {
            for (auto *b : main->findChildren<QToolButton *>("tcRailButton"))
                if (b->text() == "Música" && b->menu()) {
                    musica = b;
                    escuchar(b);
                    connect(b->menu(), &QMenu::aboutToShow, this, [this] { menuMusica(); });
                    break;
                }
        }
    }
    bool eventFilter(QObject *w, QEvent *e) override {
        if (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove || e->type() == QEvent::Drop) {
            auto *drop = static_cast<QDropEvent *>(e);
            if (!drop->mimeData()->hasUrls() || !(drop->possibleActions() & Qt::CopyAction))
                return false;
            drop->setDropAction(Qt::CopyAction);
            drop->accept();
            if (e->type() == QEvent::Drop) {
                const auto rutas = archivosDe(drop->mimeData());
                if (!rutas.isEmpty())
                    agregar(rutas);
                else
                    aviso("Suelta archivos locales desde el Explorador de archivos.", agregarBtn);
            }
            return true;
        }
        return QObject::eventFilter(w, e);
    }
    QString archivoTemporal(const QString &extension) {
        return temporal.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + extension);
    }
    void proceso(const Ref &r, const QString &exe, QStringList args, int timeout,
                 std::function<void(bool, QJsonObject)> volver, bool navegacion = false) {
        auto *p = new QProcess(this);
        if (navegacion)
            r->dibujando = true;
        else {
            tarea = p;
            enProceso = r;
        }
        pintar(r);
        p->setStandardErrorFile(QProcess::nullDevice());
        auto fin = [this, r, p, volver, navegacion](bool ok) {
            if (navegacion) {
                if (!r->dibujando)
                    return;
                r->dibujando = false;
            } else if (tarea != p || enProceso != r)
                return;
            auto data = QJsonDocument::fromJson(p->readAllStandardOutput()).object();
            if (!navegacion) {
                tarea = nullptr;
                enProceso.reset();
            }
            p->deleteLater();
            if (items.contains(r))
                volver(ok, data);
        };
        connect(p, &QProcess::finished, this,
                [fin](int code, QProcess::ExitStatus s) { fin(code == 0 && s == QProcess::NormalExit); });
        connect(p, &QProcess::errorOccurred, this, [fin](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
                fin(false);
        });
        QTimer::singleShot(timeout, p, [p] {
            if (p->state() != QProcess::NotRunning)
                p->kill();
        });
        p->start(exe, args);
        p->closeWriteChannel();
    }
    void abortar() {
        if (!tarea)
            return;
        auto *p = tarea.data();
        tarea = nullptr;
        enProceso.reset();
        disconnect(p, nullptr, this, nullptr);
        connect(p, &QProcess::finished, p, &QObject::deleteLater);
        if (p->state() == QProcess::NotRunning)
            p->deleteLater();
        else
            p->kill();
    }
    void errorArchivo(const Ref &r, QString msg) {
        r->listo = false;
        r->error = msg;
        pintar(r);
        if (r->clase == "audio" || r->avisar)
            aviso(msg, r->clase == "audio" ? musica.data() : agregarBtn.data());
        siguiente();
    }
    QPixmap mini(const QString &path, int giro = 0) {
        QImageReader reader(path);
        auto tam = reader.size();
        if (!tam.isValid())
            return {};
        reader.setScaledSize(tam.scaled(320, 180, Qt::KeepAspectRatio));
        auto im = reader.read();
        if (giro)
            im = im.transformed(QTransform().rotate(giro));
        return QPixmap::fromImage(im);
    }
    void leerPagina(const Ref &r, int n, bool cambio) {
        const auto anterior = r->miniatura;
        const auto archivo = archivoTemporal(".png");
        const bool estaba = activo(r);
        const bool conCamara = estaba && junto();
        const int clic = revision;
        proceso(
            r, worker, {r->pdf, archivo, "pdf", QString::number(n)}, 20000,
            [=, this](bool ok, QJsonObject data) {
                auto icono = mini(archivo);
                if (!ok || icono.isNull() || data["pagina"].toInt() != n || data["paginas"].toInt() < 1) {
                    if (!cambio) {
                        errorArchivo(r, data["error"].toString("No se pudo leer la presentación."));
                        return;
                    }
                    aviso("No se pudo cambiar de página. Se conservó la anterior.", r->tarjeta);
                    pintar(r);
                    siguiente();
                    return;
                }
                const auto previo = r->icono;
                const int paginaAnterior = r->pagina;
                r->icono = icono;
                r->miniatura = archivo;
                r->pagina = n;
                r->paginas = data["paginas"].toInt();
                r->listo = true;
                r->detalle = QString("Diapositiva %1 de %2").arg(n).arg(r->paginas);
                if (!r->vigente()) {
                    r->miniatura = anterior;
                    r->pagina = paginaAnterior;
                    r->icono = previo;
                    errorArchivo(r, "La presentación cambió. Vuelve a prepararla.");
                    return;
                }
                // A late page must never take over after Solo, another take, a scene change or a close.
                if (cambio && estaba && clic == revision && enPantalla() == anterior) {
                    tomar(*r, conCamara, false);
                    if (enPantalla() == anterior) {
                        r->miniatura = anterior;
                        r->pagina = paginaAnterior;
                        r->icono = previo;
                        r->detalle = QString("Diapositiva %1 de %2").arg(r->pagina).arg(r->paginas);
                    }
                }
                if (!anterior.isEmpty() && anterior != r->miniatura && enPantalla() != anterior)
                    QFile::remove(anterior);
                pintar(r);
                sincronizar();
                siguiente();
            },
            cambio);
    }
    void cambiarPagina(const Ref &r, int paso) {
        if (!items.contains(r) || !r->vigente() || !paso || r->pagina + paso < 1 || r->pagina + paso > r->paginas)
            return;
        if (r->dibujando || r == enProceso)
            return;
        foco(r);
        leerPagina(r, r->pagina + paso, true);
    }
    void prepararPresentacion(const Ref &r) {
        if (QFileInfo(r->ruta).suffix().toLower() == "pdf") {
            r->pdf = r->ruta;
            leerPagina(r, 1, false);
            return;
        }
        if (!QFileInfo(conversor).isExecutable()) {
            errorArchivo(r, "Exporta las diapositivas como PDF y suéltalas aquí.");
            return;
        }
        r->carpeta = archivoTemporal("-presentacion");
        if (!QDir().mkpath(r->carpeta)) {
            errorArchivo(r, "No hay espacio para las diapositivas.");
            return;
        }
        const auto perfil = QUrl::fromLocalFile(r->carpeta + "/perfil").toString(QUrl::FullyEncoded);
        QStringList args{"-env:UserInstallation=" + perfil,
                         "--headless",
                         "--norestore",
                         "--nodefault",
                         "--nologo",
                         "--convert-to",
                         "pdf:impress_pdf_Export",
                         "--outdir",
                         r->carpeta,
                         r->ruta};
        QString cmd = conversor;
        proceso(r, cmd, args, 90000, [this, r](bool ok, QJsonObject) {
            auto archivos = QDir(r->carpeta).entryList({"*.pdf"}, QDir::Files | QDir::Readable);
            if (!ok || archivos.size() != 1) {
                errorArchivo(r, "No pude convertir la presentación. Exporta una copia en PDF.");
                return;
            }
            r->pdf = r->carpeta + "/" + archivos.first();
            leerPagina(r, 1, false);
        });
    }
    void terminar(const Ref &r, bool ok, const QJsonObject &doc) {
        const QString clase = doc["tipo"].toString();
        if (!ok || !QStringList{"video", "imagen", "audio"}.contains(clase)) {
            errorArchivo(r, doc["error"].toString("No se pudo preparar el archivo."));
            return;
        }
        r->clase = clase;
        r->ms = doc["ms"].toInteger();
        r->listo = true;
        if (!r->vigente()) {
            errorArchivo(r, "El archivo cambió. Reintenta.");
            return;
        }
        if (clase == "audio") {
            if (r->tarjeta) {
                fila->removeWidget(r->tarjeta);
                r->tarjeta->hide();
                r->tarjeta->deleteLater();
                r->tarjeta = nullptr;
                dimension();
            }
            if (destacado == r)
                destacado.reset();
            r->detalle = "Audio · " + duracion(r->ms);
            bool existe = false;
            auto fallo = biblioteca.anadir(grupo, r->ruta, duracion(r->ms), existe);
            if (!fallo.isEmpty()) {
                errorArchivo(r, fallo);
                return;
            }
            r->enMusica = true;
            persistir();
            if (r->avisar)
                aviso((existe ? "Ya está en Música · " : "Añadido a Música · ") + r->nombre(), musica);
        } else {
            auto icono = mini(r->miniatura, doc["giro"].toInt());
            r->icono = icono;
            if (icono.isNull()) {
                errorArchivo(r, "No se pudo generar la miniatura.");
                return;
            }
            const auto tam = QString("%1 × %2").arg(doc["w"].toInt()).arg(doc["h"].toInt());
            r->detalle = clase == "imagen" ? (doc["fija"].toBool() ? "Imagen fija · " : "Imagen · ") + tam
                                           : "Video · " + duracion(r->ms) + " · " +
                                                 (doc["audio"].toBool() ? "con audio" : "sin audio") + " · " + tam;
            if (!r->tarjeta)
                crearTarjeta(r);
            pintar(r);
        }
        siguiente();
    }
    void siguiente() {
        if (tarea || grupo.isEmpty())
            return;
        for (const auto &r : items) {
            if (r->listo || !r->error.isEmpty())
                continue;
            const QFileInfo f(r->ruta);
            if (!f.isFile() || !f.isReadable() || f.size() <= 0 || f.canonicalFilePath() != r->ruta) {
                r->error = "Archivo no disponible. Vuelve a elegirlo.";
                pintar(r);
                if (r->clase == "audio")
                    aviso("Audio no disponible · " + r->nombre(), musica);
                continue;
            }
            if (!temporal.isValid()) {
                r->error = "No hay espacio temporal.";
                pintar(r);
                continue;
            }
            r->bytes = f.size();
            r->cambio = f.lastModified().toMSecsSinceEpoch();
            if (r->clase == "diapositivas") {
                prepararPresentacion(r);
                return;
            }
            r->miniatura = archivoTemporal(".png");
            proceso(r, worker, {r->ruta, r->miniatura, tipoArchivo(r->ruta) == "imagen" ? "imagen" : "av"}, 16000,
                    [this, r](bool ok, QJsonObject doc) { terminar(r, ok, doc); });
            return;
        }
    }

  public:
    Bandeja(QMainWindow *ventana, QObject *owner, QString helper, QString home, QString guardarEn,
            QString folderAudio, Action accion, std::function<void()> solo, std::function<QString()> salida,
            std::function<bool()> enDuo, std::function<void(QString)> avisar)
        : QObject(owner), main(ventana), worker(helper), folder(home), store(guardarEn), biblioteca(folderAudio),
          tomar(accion), retirar(solo), nota(avisar), enPantalla(salida), junto(enDuo) {
        for (const auto &dir : {qEnvironmentVariable("ProgramFiles"), qEnvironmentVariable("ProgramFiles(x86)")}) {
            auto file = dir + "/LibreOffice/program/soffice.exe";
            if (!dir.isEmpty() && QFileInfo(file).isExecutable()) { conversor = file; break; }
        }
        acomodar();
    }
    void abrir(bool audio = false) {
        QString sonidos = "*.wav *.mp3 *.m4a *.flac *.aac *.aiff *.aif *.caf *.opus *.ogg *.wma";
        const auto filtro = audio ? "Audio (" + sonidos + ")"
                                  : "Videos, imágenes, diapositivas y audios (*.mp4 *.mov *.m4v *.mkv *.webm *.avi "
                                    "*.mpg *.mpeg *.ts *.m2ts *.jpg *.jpeg *.png *.webp *.heic *.heif *.avif *.tif "
                                    "*.tiff *.gif *.bmp *.pdf *.pptx *.ppt *.odp " +
                                        sonidos + ")";
        auto files = QFileDialog::getOpenFileNames(
            main, audio ? "Añadir a Música" : "Preparar medios para el directo", folder, filtro);
        if (!files.isEmpty()) {
            folder = QFileInfo(files.first()).absolutePath();
            agregar(files);
        }
    }
    void agregar(const QStringList &files) {
        if (grupo.isEmpty())
            return;
        int nuevos = 0, repetidos = 0, omitidos = 0, musicales = 0;
        Ref ultimo;
        for (auto &input : files) {
            QFileInfo info(input);
            auto path = info.canonicalFilePath();
            if (path.isEmpty())
                path = input;
            auto tipo = tipoArchivo(path);
            if (!QDir::isAbsolutePath(path) || tipo.isEmpty() || info.isDir() || path.contains(QChar::Null)) {
                ++omitidos;
                continue;
            }
            auto it = std::find_if(items.cbegin(), items.cend(), [&](const Ref &r) { return r->ruta == path; });
            if (it != items.cend()) {
                ++repetidos;
                auto r = *it;
                if (r->tarjeta)
                    ultimo = r;
                if (!r->vigente() && r != enProceso) {
                    r->error.clear();
                    r->listo = false;
                    r->enMusica = false;
                    r->avisar = guardar;
                }
                continue;
            }
            if (items.size() >= maxItems) {
                ++omitidos;
                continue;
            }
            auto r = std::make_shared<Item>();
            r->ruta = path;
            r->clase = tipo;
            r->avisar = guardar;
            items.append(r);
            if (tipo == "audio")
                ++musicales;
            else {
                crearTarjeta(r);
                ultimo = r;
            }
            ++nuevos;
        }
        if (ultimo)
            foco(ultimo);
        if (nuevos)
            persistir();
        siguiente();
        if (guardar) {
            QStringList mensajes;
            if (nuevos > musicales)
                mensajes << QString("Fila inferior · %1").arg(nuevos - musicales);
            if (musicales)
                mensajes << QString("Música · %1").arg(musicales);
            if (repetidos)
                mensajes << QString("Ya añadidos · %1").arg(repetidos);
            if (omitidos)
                mensajes << QString("Omitidos · %1").arg(omitidos);
            if (!mensajes.isEmpty())
                nota(mensajes.join("   /   ") + ". Programa sin cambios.");
        }
    }
    void restaurar(const QString &id) {
        if (grupo == id)
            return;
        ++revision;
        abortar();
        for (const auto &r : items)
            if (r->tarjeta) {
                r->tarjeta->hide();
                r->tarjeta->deleteLater();
            }
        destacado.reset();
        items.clear();
        grupo = id;
        ultimoActivo.clear();
        if (fila && banda)
            while (fila->count())
                delete fila->takeAt(0);
        dimension();
        if (grupo.isEmpty() || store.isEmpty())
            return;
        QFile f(store);
        if (!f.open(QIODevice::ReadOnly) || f.size() > 1024 * 1024)
            return;
        const auto a = QJsonDocument::fromJson(f.readAll()).object().value(grupo).toArray();
        QStringList files;
        for (auto val : a)
            if (val.isString() && files.size() < maxItems)
                files << val.toString();
        guardar = false;
        agregar(files);
        guardar = true;
    }
    void sincronizar() {
        if (!banda || !agregarBtn || !musica)
            acomodar();
        const auto nueva = enPantalla();
        if (nueva == ultimoActivo)
            return;
        auto old = ultimoActivo;
        ultimoActivo = nueva;
        ++revision;
        for (const auto &r : items)
            if (r->usar() == nueva || r->usar() == old)
                pintar(r);
    }
    void abrirMusica() {
        if (musica && musica->isVisible())
            musica->showMenu();
        else
            abrir(true);
    }
    bool esDeLaFila(const QString &ruta) const {
        if (ruta.isEmpty())
            return false;
        return std::any_of(items.cbegin(), items.cend(),
                           [&](const Ref &r) { return r->tarjeta && r->usar() == ruta; });
    }
    QWidget *entrada() const { return agregarBtn; }
    QToolButton *botonMusica() const { return musica; }
    TarjetaMedio *tarjeta(int i) const {
        auto r = items.value(i);
        return r ? r->tarjeta.data() : nullptr;
    }
    int cantidad() const { return int(items.size()); }
    int cantidadVisual() const { return banda && fila ? fila->count() : 0; }
    const Elemento *elemento(int i) const { return items.value(i).get(); }
    const Elemento *seleccion() const { return destacado && destacado->listo ? destacado.get() : nullptr; }
    void seleccionarFila(int i) {
        auto r = items.value(i);
        if (r && r->tarjeta)
            foco(r);
    }
    void tomarActual(bool camara = false) {
        if (destacado)
            usar(destacado, camara, !camara);
    }
    void removerTarjeta(int i) {
        if (auto r = items.value(i))
            descartar(r);
    }
    ~Bandeja() override {
        abortar();
        if (banda)
            delete banda.data();
    }
};
} // namespace productor
