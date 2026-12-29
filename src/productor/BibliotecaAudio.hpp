// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSettings>
#include <QSet>

namespace productor {
// The stock Música button reads this manifest on every refresh. Keep the current
// file name, selection, gain, camera metadata and all pre-existing track fields.
class BibliotecaAudio {
    QString folder;
    static constexpr qint64 limite = 256 * 1024;
    QString manifest() const { return QDir(folder).filePath("playlist.json"); }
    QString ruta(const QJsonValue &v) const {
        auto path = v.toObject().value("path").toString();
        if (path.isEmpty())
            return {};
        QFileInfo info(QDir(folder).absoluteFilePath(path));
        auto canonical = info.canonicalFilePath();
        return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
    }
    bool leer(const QString &grupo, QJsonObject &obj) const {
        if (grupo.isEmpty() || folder.isEmpty())
            return false;
        QFile archivo(manifest());
        if (!archivo.exists()) {
            obj = {{"collection", ""}, {"tracks", QJsonArray{}}};
            return true;
        }
        if (!archivo.open(QIODevice::ReadOnly) || archivo.size() > limite || archivo.size() == 0)
            return false;
        auto doc = QJsonDocument::fromJson(archivo.readAll());
        obj = doc.object();
        return doc.isObject() && obj["collection"].toString().isEmpty() && obj["tracks"].isArray();
    }
    QString guardar(QJsonObject obj, const QJsonArray &tracks) {
        obj["tracks"] = tracks;
        const auto bytes = QJsonDocument(obj).toJson(QJsonDocument::Indented);
        if (bytes.size() > limite)
            return "La lista de Música está llena.";
        QSaveFile out(manifest());
        if (!out.open(QIODevice::WriteOnly))
            return "Música no se puede guardar.";
        out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        if (out.write(bytes) != bytes.size() || !out.commit())
            return "Se conservó la lista anterior de Música.";
        return {};
    }

  public:
    explicit BibliotecaAudio(const QString &path) : folder(path) {}
    QString anadir(const QString &grupo, const QString &file, const QString &duracion, bool &ya) {
        ya = false;
        if (folder.isEmpty() || !QDir().mkpath(folder))
            return "Revisa la carpeta de Música.";
        QLockFile lock(manifest() + ".lock");
        if (!lock.tryLock(0))
            return "Música está ocupada. Reintenta.";
        QJsonObject data;
        if (!leer(grupo, data))
            return "Abre la colección de tu biblioteca Música para importar audios.";
        auto tracks = data["tracks"].toArray();
        for (const auto &v : tracks)
            if (ruta(v) == file) {
                ya = true;
                return {};
            }
        if (tracks.size() >= 128)
            return "Música admite 128 pistas. Retira una y reintenta.";
        auto nombre = QFileInfo(file).completeBaseName().simplified().left(137);
        nombre.replace('&', "y");
        if (nombre.isEmpty())
            nombre = "Audio";
        const auto base = nombre + " · " + duracion;
        QString titulo = base;
        int numero = 2;
        QSet<QString> nombres;
        for (const auto &v : tracks)
            nombres.insert(v.toObject()["title"].toString().toCaseFolded());
        while (nombres.contains(titulo.toCaseFolded()))
            titulo = base + " (" + QString::number(numero++) + ")";
        tracks.append(QJsonObject{{"title", titulo}, {"path", file}, {"tcImportado", true}});
        return guardar(data, tracks);
    }
    QJsonArray importados(const QString &grupo) const {
        QJsonObject data;
        QJsonArray resultado;
        if (leer(grupo, data))
            for (const auto &v : data.value("tracks").toArray())
                if (v.toObject().value("tcImportado").toBool())
                    resultado.append(v);
        return resultado;
    }
    QString retirar(const QString &grupo, const QString &archivo) {
        QLockFile lock(manifest() + ".lock");
        if (!lock.tryLock(0))
            return "Música está ocupada. Reintenta.";
        QJsonObject obj;
        if (!leer(grupo, obj))
            return "No se pudo leer Música.";
        QSettings ajustes(QDir(folder).filePath("music.ini"), QSettings::IniFormat);
        auto tracks = obj.value("tracks").toArray();
        for (int i = 0; i < tracks.size(); ++i) {
            auto actual = tracks.at(i).toObject();
            if (actual.value("tcImportado").toBool() && actual.value("path").toString() == archivo) {
                tracks.removeAt(i);
                auto error=guardar(obj,tracks);
                if (error.isEmpty() && ajustes.value("track").toString()==archivo)
                    ajustes.remove("track");
                return error;
            }
        }
        return "La pista ya no está en Música.";
    }
};
} // namespace productor
