// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QtCore/QDir>
#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>

namespace productor {
struct Pasaje {
    QString ref, texto, error;
};

namespace referencias {
inline const QJsonObject &biblia() {
    static const QJsonObject datos = [] {
        QFile f(QCoreApplication::applicationDirPath() + "/../../data/tchurch/RV1909.json");
        if (!f.open(QIODevice::ReadOnly) || f.size() > 12 * 1024 * 1024) return QJsonObject{};
        return QJsonDocument::fromJson(f.readAll()).object();
    }();
    return datos;
}
inline QJsonArray capitulo(int libro, int cap) {
    const auto key = QString("%1/%2").arg(libro).arg(cap);
    return biblia().value("chapters").toObject().value(key).toArray();
}

inline QString normalizar(QString s) {
    s = s.toLower().normalized(QString::NormalizationForm_D);
    s.remove(QRegularExpression(R"(\p{M})"));
    s.replace(QRegularExpression("[–—]"), "-");
    s.replace(QRegularExpression("[^a-z0-9:-]+"), " ");
    s.replace(QRegularExpression("(?<=[a-z])(?=[0-9])|(?<=[0-9])(?=[a-z])"), " ");
    s.replace(":", " : ").replace("-", " - ");
    return s.simplified();
}

struct Indice {
    QStringList libros;
    QHash<QString, int> nombres;

    Indice() {
        auto datos = biblia().value("books").toArray();
        if (datos.size() != 66)
            return;
        for (auto valor : datos) {
            auto libro = valor.toObject();
            libros << libro.value("name").toString();
            for (auto campo : {"name", "code", "usfm"})
                nombres.insert(normalizar(libro.value(campo).toString()), int(libros.size()));
        }
        for (const auto &alias : QStringList{"cantares", "cantar"})
            nombres.insert(alias, 22);
        nombres.insert("salmo", 19);
        nombres.insert("sal", 19);
        nombres.insert("hechos de los apostoles", 44);
        nombres.insert("hch", 44);
        nombres.insert("ap", 66);
        nombres.insert("stg", 59);
    }
};

// Consumes one number at a time, leaving the next one for the verse.
inline int numero(const QStringList &tokens, int &i) {
    static const auto unidades =
        QStringLiteral("cero uno dos tres cuatro cinco seis siete ocho nueve diez once doce trece catorce quince "
                       "dieciseis diecisiete dieciocho diecinueve veinte veintiuno veintidos veintitres veinticuatro "
                       "veinticinco veintiseis veintisiete veintiocho veintinueve")
            .split(' ');
    static const auto decenas =
        QStringLiteral("veinte treinta cuarenta cincuenta sesenta setenta ochenta noventa").split(' ');
    bool digitos = false;
    int n = tokens.value(i).toInt(&digitos);
    if (digitos) {
        ++i;
        return n;
    }
    if (tokens.value(i) == "cien") {
        ++i;
        return 100;
    }
    const int cien = tokens.value(i) == "ciento" ? 100 : 0;
    if (cien)
        ++i;
    auto d = decenas.indexOf(tokens.value(i));
    if (d >= 0) {
        ++i;
        n = int(d + 2) * 10;
        auto u = unidades.indexOf(tokens.value(i + 1));
        if (tokens.value(i) == "y" && u >= 1 && u <= 9) {
            i += 2;
            n += int(u);
        }
        return cien + n;
    }
    n = int(unidades.indexOf(tokens.value(i)));
    if (n < 0)
        return -1;
    ++i;
    return cien + n;
}
} // namespace referencias

inline Pasaje buscar(const QString &entrada, const QString &version = "RV1909") {
    using namespace referencias;
    static const Indice indice;
    auto error = [](const QString &motivo) { return Pasaje{{}, {}, motivo}; };
    if (indice.libros.isEmpty())
        return error("Falta el índice bíblico local.");
    QString s = normalizar(entrada);
    s.replace(QRegularExpression(R"(\b(?:primera?|i)\b)"), "1");
    s.replace(QRegularExpression(R"(\b(?:segund[oa]|ii)\b)"), "2");
    s.replace(QRegularExpression(R"(\b(?:tercera?|iii)\b)"), "3");
    const auto epistola = QStringLiteral(
        R"( (?:a |o )?(?:carta |epistola )?(?:de |a los |a )?(?=samuel|reyes|cronicas|corintios|tesalonicenses|timoteo|pedro|juan))");
    s.replace(QRegularExpression(R"(\b(1|uno))" + epistola), "1 ");
    s.replace(QRegularExpression(R"(\b(2|dos))" + epistola), "2 ");
    s.replace(QRegularExpression(R"(\b(3|tres))" + epistola), "3 ");
    const auto tokens = s.split(' ', Qt::SkipEmptyParts);
    int libro = 0, i = 0;
    for (int pos = 0; pos < tokens.size(); ++pos) {
        for (int len = qMin(4, int(tokens.size()) - pos); len > 0; --len) {
            int id = indice.nombres.value(tokens.mid(pos, len).join(' '));
            if (!id)
                continue;
            if (libro)
                return error("Indica una sola referencia.");
            if (pos &&
                (tokens[pos - 1].at(0).isDigit() || tokens[pos - 1] == "iv" || tokens[pos - 1].startsWith("cuart")))
                return {};
            libro = id;
            i = pos + len;
            pos = i - 1;
            break;
        }
    }
    if (!libro)
        return {};
    const auto nombre = indice.libros.at(libro - 1);
    auto tomar = [&](const QString &palabra) {
        if (tokens.value(i) != palabra)
            return false;
        ++i;
        return true;
    };
    tomar("capitulo") || tomar("cap");
    const int cap = numero(tokens, i);
    if (cap < 0)
        return {};
    if (cap == 0 || cap > 150)
        return error("Revisa el capítulo de " + nombre + ".");
    tomar(":");
    tomar("del");
    tomar("versiculo") || tomar("versiculos") || tomar("verso") || tomar("versos") || tomar("v");
    const int inicio = numero(tokens, i);
    if (inicio < 0)
        return error(QString("Indica un versículo de %1 %2.").arg(nombre).arg(cap));
    int fin = inicio;
    if (tomar("-") || tomar("al") || tomar("hasta") || tomar("a")) {
        tomar("el");
        tomar("versiculo");
        fin = numero(tokens, i);
    }
    if (inicio < 1 || fin < inicio || fin - inicio >= 10)
        return error("Elige de uno a diez versículos consecutivos.");
    if (tokens.value(i) == ":" || tokens.value(i) == "-" || tokens.value(i) == "y" || numero(tokens, i) >= 0)
        return error("Indica una sola referencia o un rango continuo.");
    const auto v = version.trimmed().toUpper();
    if (v != "RV1909") return error("La versión disponible es Reina-Valera 1909.");
    const auto texto = capitulo(libro,cap);
    if (texto.isEmpty())
        return error(QString("No se encontró %1 %2 en %3.").arg(nombre).arg(cap).arg(v));
    if (fin > texto.size())
        return error(QString("%1 %2 tiene %3 versículos en %4.").arg(nombre).arg(cap).arg(texto.size()).arg(v));
    QStringList partes;
    for (int n = inicio; n <= fin; ++n) {
        const auto verso = texto.at(n - 1).toString();
        if (verso.trimmed().isEmpty())
            return error("El versículo no está disponible en esta versión.");
        partes << (inicio == fin ? verso : QString::number(n) + " " + verso);
    }
    auto ref = QString("%1 %2:%3").arg(nombre).arg(cap).arg(inicio);
    if (fin != inicio)
        ref += "-" + QString::number(fin);
    return {ref + " · " + v, partes.join('\n'), {}};
}
} // namespace productor
