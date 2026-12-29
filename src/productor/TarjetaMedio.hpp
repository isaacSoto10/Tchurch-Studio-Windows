// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QToolButton>
#include <QStyle>
#include <QWidget>
#include <functional>
#include "VistaProductor.hpp"

namespace productor {
// A thumbnail occupies exactly the same 166 × 124 slot as the studio's original sources.
class VisorMedio final : public QPushButton {
    QPixmap contenido;

  public:
    explicit VisorMedio(QWidget *padre) : QPushButton(padre) {}
    void pintar(const QPixmap &thumb) {
        contenido = thumb;
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(rect(), 5, 5);
        p.setClipPath(clip);
        p.fillRect(rect(), QColor("#1c202c"));
        if (!contenido.isNull()) {
            QRect centro(QPoint(0, 0), contenido.size().scaled(size(), Qt::KeepAspectRatio));
            centro.moveCenter(rect().center());
            p.drawPixmap(centro, contenido);
        } else {
            p.setPen(QColor("#f0f1f7"));
            auto f = font();
            f.setPixelSize(12);
            p.setFont(f);
            p.drawText(rect(), Qt::AlignCenter, text());
        }
        if (hasFocus() || underMouse()) {
            p.setPen(QPen(QColor("#8271d1"), 2));
            p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 4, 4);
        }
    }
};
class TarjetaMedio final : public QWidget {
    VisorMedio *imagen;
    QPushButton *eliminar, *anterior, *siguiente, *nombre, *ojo;
    QLabel *insignia, *numero;
    QToolButton *opciones;
    bool slides = false;
    QString titulo;

  public:
    std::function<void()> cambiar, quitar;
    std::function<void(int)> pagina;
    std::function<void(QMenu *)> prepararMenu;
    explicit TarjetaMedio(const QString &file, QWidget *parent) : QWidget(parent), titulo(file.simplified()) {
        setObjectName("tcTile");
        setAttribute(Qt::WA_StyledBackground);
        setFixedSize(166, 124);
        setProperty("onStage", false);
        setProperty("selected", false);
        imagen = new VisorMedio(this);
        imagen->setObjectName("tcVistaMedio");
        imagen->setFixedSize(160, 90);
        imagen->setCursor(Qt::PointingHandCursor);
        imagen->setStyleSheet("QPushButton{padding:0;border:0;border-radius:6px;background:#1d202e;color:#f2f4fb;"
                              "font-size:12px;}QPushButton:hover,QPushButton:focus{border:2px solid #7660ca;}");
        imagen->setGeometry(3, 3, 160, 90);
        insignia = new QLabel(imagen);
        insignia->setTextFormat(Qt::PlainText);
        insignia->setAttribute(Qt::WA_TransparentForMouseEvents);
        eliminar = new QPushButton("×", imagen);
        eliminar->setObjectName("tcTileRemove");
        eliminar->setFixedSize(21, 21);
        eliminar->setStyleSheet("QPushButton{background:rgba(18,20,33,195);color:#fff;border:0;border-radius:5px;"
                                "padding:0;font-size:17px;}QPushButton:hover{background:#a1243c;}");
        eliminar->setAccessibleName("Quitar de la fila · " + titulo);
        eliminar->setToolTip("Quitar de la fila y conservar el archivo");
        eliminar->setCursor(Qt::PointingHandCursor);
        eliminar->move(135, 4);
        ojo = new QPushButton(this);
        ojo->setFixedSize(22, 24);
        ojo->move(4, 96);
        ojo->setCursor(Qt::PointingHandCursor);
        ojo->setStyleSheet("QPushButton{background:transparent;border:0;padding:0;}QPushButton:hover{background:#"
                           "eeebfa;border-radius:4px;}");
        connect(ojo, &QPushButton::clicked, this, [this] {
            if (cambiar)
                cambiar();
        });
        auto paso = [&](QString texto, int n) {
            auto *b = new QPushButton(texto, this);
            b->setFixedSize(26, 25);
            b->setStyleSheet("QPushButton{padding:0;border:0;background:transparent;color:#4c4088;font-size:21px;}"
                             "QPushButton:hover,QPushButton:focus{background:#ece8fc;border-radius:4px;}"
                             "QPushButton:disabled{color:#b2b7c4;}");
            const auto nombre = n < 0 ? "Diapositiva anterior" : "Siguiente diapositiva";
            b->setAccessibleName(nombre);
            b->setCursor(Qt::PointingHandCursor);
            connect(b, &QPushButton::clicked, this, [this, n] {
                if (pagina)
                    pagina(n);
            });
            return b;
        };
        anterior = paso("‹", -1);
        siguiente = paso("›", 1);
        nombre = new QPushButton(this);
        nombre->setObjectName("tcTileName");
        nombre->setCursor(Qt::PointingHandCursor);
        nombre->setMinimumWidth(0);
        nombre->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        numero = new QLabel(this);
        numero->setAlignment(Qt::AlignCenter);
        numero->setStyleSheet("QLabel{color:#413864;background:transparent;font-size:12px;font-weight:650;}");
        opciones = new QToolButton(this);
        opciones->setObjectName("tcTileMore");
        opciones->setText("•••");
        opciones->setFixedSize(27, 25);
        opciones->setAccessibleName("Opciones de " + titulo);
        opciones->setCursor(Qt::PointingHandCursor);
        opciones->setStyleSheet(
            "QToolButton{color:#45495b;border:none;background:transparent;padding:0;font-size:10px;}QToolButton::"
            "menu-indicator{image:none;width:0;}QToolButton:hover{background:#eeeafb;}");
        opciones->setPopupMode(QToolButton::InstantPopup);
        auto *menu = new QMenu(opciones);
        opciones->setMenu(menu);
        connect(menu, &QMenu::aboutToShow, menu, [this, menu] {
            menu->clear();
            if (prepararMenu)
                prepararMenu(menu);
        });
        anterior->move(5, 95);
        siguiente->move(101, 95);
        numero->setGeometry(34, 95, 65, 25);
        nombre->setGeometry(28, 95, 106, 25);
        opciones->move(135, 95);
        connect(imagen, &QPushButton::clicked, this, [this] {
            if (cambiar)
                cambiar();
        });
        connect(nombre, &QPushButton::clicked, this, [this] {
            if (cambiar)
                cambiar();
        });
        connect(eliminar, &QPushButton::clicked, this, [this] {
            if (quitar)
                quitar();
        });
    }
    void pintar(const QPixmap &mini, QString tipo, QString detalle, int hoja, int total, bool listo, bool error,
                bool ocupado, bool activo, bool seleccionado) {
        slides = tipo == "diapositivas" && total > 0;
        if (property("onStage").toBool() != activo || property("selected").toBool() != seleccionado) {
            setProperty("onStage", activo);
            setProperty("selected", seleccionado);
            style()->unpolish(this);
            style()->polish(this);
            update();
        }
        const auto accion = error    ? QString("Reintentar")
                            : activo ? QString("Quitar de Programa")
                                     : QString("Mostrar en Programa");
        const auto ficha = titulo + (slides ? QString(" · %1 / %2").arg(hoja).arg(total) : QString{});
        imagen->setAccessibleName(accion + " · " + ficha);
        imagen->setToolTip((accion + " · " + ficha + "\n" + detalle).toHtmlEscaped());
        opciones->setToolTip(ficha.toHtmlEscaped());
        nombre->setToolTip(imagen->toolTip());
        nombre->setAccessibleName(imagen->accessibleName());
        imagen->setEnabled((listo || error) && !ocupado);
        nombre->setEnabled(imagen->isEnabled());
        imagen->setText(!error && listo ? QString{}
                        : error         ? QString("Reintentar")
                        : ocupado       ? QString("Preparando…")
                                        : QString("En espera"));
        imagen->pintar(error ? QPixmap{} : mini);
        imagen->setFixedSize(160, 90);
        imagen->move(3, 3);
        ojo->setAccessibleName(imagen->accessibleName());
        ojo->setToolTip(imagen->toolTip());
        ojo->setVisible(!slides);
        ojo->setEnabled(imagen->isEnabled());
        QPixmap icono(36, 36);
        icono.fill(Qt::transparent);
        QPainter lapiz(&icono);
        lapiz.setRenderHint(QPainter::Antialiasing);
        lapiz.setPen(QPen(activo ? QColor("#008962") : QColor("#59637d"), 2.5));
        QPainterPath forma;
        forma.moveTo(2, 18);
        forma.cubicTo(9, 4, 27, 4, 34, 18);
        forma.cubicTo(27, 32, 9, 32, 2, 18);
        lapiz.drawPath(forma);
        lapiz.drawEllipse(QPoint(18, 18), 4, 4);
        if (!activo)
            lapiz.drawLine(5, 4, 31, 32);
        lapiz.end();
        icono.setDevicePixelRatio(2);
        ojo->setIcon(QIcon(icono));
        ojo->setIconSize({16, 16});
        QString color = activo ? "#0a6959" : error ? "#a23345" : "rgba(14,17,29,190)";
        insignia->setStyleSheet(
            "QLabel{border-radius:4px;padding:2px 5px;font-size:10px;font-weight:650;color:white;background:" +
            color + ";}");
        QString corto = tipo == "imagen"  ? "Imagen"
                        : tipo == "video" ? "Video"
                        : tipo == "audio" ? "Audio"
                                          : "Presentación";
        if (tipo == "video" && listo)
            corto = detalle.section(" · ", 1, 1);
        if (slides)
            corto = insignia->fontMetrics().elidedText(titulo, Qt::ElideMiddle, 111);
        insignia->setText(activo ? "En programa" : error ? "No disponible" : corto);
        insignia->adjustSize();
        insignia->move(4, 4);
        eliminar->setVisible(!activo);
        nombre->setVisible(!slides);
        nombre->setText(nombre->fontMetrics().elidedText(titulo, Qt::ElideMiddle, 102).replace("&", "&&"));
        for (auto *b : {anterior, siguiente}) {
            b->setVisible(slides);
            b->setToolTip(activo ? "Cambiar en Programa" : "Cambiar solo la miniatura");
        }
        anterior->setEnabled(hoja > 1 && !ocupado);
        siguiente->setEnabled(hoja < total && !ocupado);
        numero->setVisible(slides);
        numero->setText(QString("%1 / %2").arg(hoja).arg(total));
        numero->setToolTip(titulo.toHtmlEscaped());
    }
    bool separada() const {
        return imagen->geometry().top() <= 5 &&
               imagen->geometry().bottom() < (slides ? numero->geometry() : nombre->geometry()).top();
    }
    void pulsar() { imagen->click(); }
    void avanzar(int paso) { (paso > 0 ? siguiente : anterior)->click(); }
};
} // namespace productor
