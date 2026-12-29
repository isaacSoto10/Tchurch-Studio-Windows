// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QMenu>
#include <QTabBar>
#include <QKeyEvent>
#include <QToolTip>
#include <QLabel>
#include <QFileInfo>
#include <functional>

namespace productor {

inline void rotular(QPushButton *boton, const QString &texto) {
    if (boton->text() != texto)
        boton->setText(texto);
    if (boton->accessibleName() != texto)
        boton->setAccessibleName(texto);
}

inline void breve(QLabel *etiqueta, const QString &texto) {
    etiqueta->setToolTip(texto.toHtmlEscaped());
    const auto corto = etiqueta->fontMetrics().elidedText(texto.simplified(), Qt::ElideRight,
                                                          qMax(110, etiqueta->contentsRect().width() - 3));
    if (etiqueta->text() != corto)
        etiqueta->setText(corto);
}

inline void resaltar(QPushButton *boton, bool activo) {
    if (boton->property("activo").toBool() == activo)
        return;
    boton->setProperty("activo", activo);
    boton->style()->unpolish(boton);
    boton->style()->polish(boton);
    boton->update();
}

inline bool aptoParaMesa(const QString &archivo, bool musica) {
    static const QStringList video{"mp4", "mkv", "mov", "m4v", "webm"};
    static const QStringList audio{"mp3", "m4a", "wav", "flac", "aac"};
    const QFileInfo info(archivo);
    return info.isFile() && info.isReadable() && info.size() > 0 &&
           (musica ? audio : video).contains(info.suffix().toLower());
}

// A deliberate drop only queues a local file. It never starts playback.
class EntradaVideo final : public QPushButton {
  public:
    std::function<void(QString, bool)> alSoltar;
    std::function<QStringList(const QMimeData *)> varios;
    std::function<void(QStringList)> recibir;
    explicit EntradaVideo() : QPushButton("Añadir video…") {
        setAccessibleName("Añadir video…");
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAcceptDrops(true);
        setToolTip("Elige un video o arrastra aquí un archivo de video o música.");
    }

    static QString ruta(const QMimeData *datos) {
        if (!datos || !datos->hasUrls() || datos->urls().size() != 1)
            return {};
        const auto u = datos->urls().first();
        if (!u.isLocalFile() || !u.host().isEmpty() || u.hasQuery() || u.hasFragment())
            return {};
        auto ruta = u.toLocalFile();
        return aptoParaMesa(ruta, false) || aptoParaMesa(ruta, true) ? ruta : QString();
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if ((e->possibleActions() & Qt::CopyAction) && (varios ? e->mimeData()->hasUrls() : !ruta(e->mimeData()).isEmpty())) {
            setDown(true);
            e->setDropAction(Qt::CopyAction);
            e->accept();
        } else
            e->ignore();
    }
    void dragLeaveEvent(QDragLeaveEvent *e) override {
        setDown(false);
        e->accept();
    }
    void dropEvent(QDropEvent *e) override {
        setDown(false);
        if (varios && recibir) {
            const auto files = varios(e->mimeData());
            if (!(e->possibleActions() & Qt::CopyAction)) { e->ignore(); return; }
            e->setDropAction(Qt::CopyAction); e->accept(); recibir(files); return;
        }
        const auto archivo = ruta(e->mimeData());
        if (archivo.isEmpty() || !(e->possibleActions() & Qt::CopyAction)) {
            e->ignore();
            return;
        }
        e->setDropAction(Qt::CopyAction);
        e->accept();
        if (alSoltar)
            alSoltar(archivo, aptoParaMesa(archivo, true));
    }
};

inline const char *estiloMesa() {
    return R"(
    QWidget#tcProductorBody, QWidget#tcPage {background:#181e25;color:#f4f5fa;}
    #tcProductorBody QWidget#tcBloque {background:#202931;border:1px solid #313d46;border-radius:9px;}
    #tcProductorBody QLabel {color:#eef1f5;font-size:13px;font-weight:550;background:transparent;border:0;}
    #tcProductorBody QLabel[hint="true"] {color:#b7c5d0;font-size:12px;font-weight:400;}
    #tcProductorBody QLabel#tcState {color:#a3e1c5;font-weight:700;font-size:11px;}
    #tcProductorBody QLabel#tcNota {color:#ebd298;font-size:12px;font-weight:500;}
    #tcProductorBody QLabel#tcSub {color:#c4cdda;font-size:11px;font-weight:700;letter-spacing:0.6px;}
    #tcProductorBody QPushButton {background:#2c3742;color:#f7f8fb;border:1px solid #404e5b;border-radius:6px;font-size:12px;font-weight:600;padding:4px 4px;min-height:18px;}
    #tcProductorBody QPushButton:hover {background:#40505f;}
    #tcProductorBody QPushButton:pressed {background:#4b6071;}
    #tcProductorBody QPushButton[primary="true"] {color:#241e14;background:#edcb89;border-color:#edcb89;}
    #tcProductorBody QPushButton[primary="true"]:hover {background:#ffe1a2;}
    #tcProductorBody QPushButton[activo="true"] {color:#f7d69b;border-color:#cba563;background:#493f32;}
    #tcProductorBody QPushButton#modoContinuo:checked {background:#244836;color:#b2f5d2;border-color:#539877;}
    #tcProductorBody QPushButton#tcSoltar {background:#202b35;color:#f4e2b9;border:1px dashed #9a895f;border-radius:8px;min-height:42px;padding:4px;font-size:12px;}
    #tcProductorBody QPushButton#tcSoltar:hover, #tcProductorBody QPushButton#tcSoltar:pressed {background:#433826;border:1px solid #eccb86;}
    #tcProductorBody QPushButton#tcCut {color:#ffc3ba;border-color:#735052;background:#34282b;font-size:11px;padding:1px 6px;}
    #tcProductorBody QPushButton#tcCut:hover {background:#563536;}
    #tcProductorBody QPushButton#tcLink {background:transparent;color:#c6d1df;border-color:transparent;font-size:12px;padding:1px 3px;}
    #tcProductorBody QPushButton#tcLink:hover {background:#354250;color:white;}
    #tcProductorBody QPushButton:disabled {color:#8795a2;background:#242c34;border-color:#34414b;}
    #tcProductorBody QPushButton:focus {border-color:#f0cb86;}
    #tcProductorBody QPushButton::menu-indicator {image:none;width:0;height:0;}
    #tcProductorBody QLineEdit,#tcProductorBody QPlainTextEdit,#tcProductorBody QComboBox,#tcProductorBody QSpinBox {background:#11171d;color:#f7f8fb;border:1px solid #475767;padding:4px;border-radius:6px;font-size:13px;min-height:18px;selection-background-color:#61549a;}
    #tcProductorBody QLineEdit:focus,#tcProductorBody QPlainTextEdit:focus {border-color:#e1c687;}
    #tcProductorBody QLineEdit#tcPedido {padding:5px 6px;}
    #tcProductorBody QTabBar {background:#181e25;border:0;}
    #tcProductorBody QTabBar::tab {padding:6px 3px;background:#181e25;color:#bbc5d1;border-bottom:2px solid #394550;font-size:12px;font-weight:600;}
    #tcProductorBody QTabBar::tab:selected {color:#f2d49b;border-bottom-color:#eecb89;}
    #tcProductorBody QTabBar::tab:hover {background:#2b3540;}
    #tcProductorBody QCheckBox {color:#dae2eb;font-size:12px;background:transparent;}
    #tcProductorBody QSlider::groove:horizontal {background:#52606c;border:0;height:4px;border-radius:2px;}
    #tcProductorBody QSlider::sub-page:horizontal {background:#e6c486;border-radius:2px;}
    #tcProductorBody QSlider::handle:horizontal {background:#f8dcab;border:0;width:12px;margin:-4px 0;border-radius:6px;}
    )";
}

} // namespace productor
