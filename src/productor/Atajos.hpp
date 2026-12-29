// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "Orden.hpp"
#include "Referencias.hpp"

namespace productor {

// Only a complete cue may change the stage. The optional leading name also works
// with the punctuation produced by the Spanish transcriber.
inline bool invocaProductor(const QString &entrada) {
    static const QRegularExpression nombre(
        R"(^(?:(?:oye|ey) )?(?:productor(?:a)?|director(?:a)?|asistente|copiloto|coanfitrion|ia|copresentador|gpt)(?: :)? )");
    return nombre.match(referencias::normalizar(entrada)).hasMatch();
}

inline QString sinInvocacion(QString texto) {
    static const QRegularExpression nombre(
        R"(^(?:(?:oye|ey),?\s+)?(?:productor(?:a)?|director(?:a)?|asistente|copiloto|coanfitri[oó]n|ia|copresentador|gpt)[,:]?\s+)",
        QRegularExpression::CaseInsensitiveOption);
    return texto.trimmed().remove(nombre).trimmed();
}

inline bool peticionEditorial(const QString &entrada) {
    // Keep unknown controls, pasted notes and secrets out of the question path.
    auto s = referencias::normalizar(sinInvocacion(entrada));
    static const QRegularExpression consulta(
        R"(^(?:que|como|por que|para que|quien(?:es)?|cual(?:es)?|donde|cuando|cuant[oa]s?|puedes (?:explicar|resumir|comparar|darme|ayudarme)|responde(?:me)?|dime|explica(?:me)?|resume(?:me)?|analiza|compara|refuta|desarrolla|argumenta|ayudame|dame (?:un|una|dos|tres|ideas|ejemplos|argumentos)|sugiere(?:me)?|prepara(?:me)? (?:un |una )?(?:respuesta|pregunta|objecion|resumen)|haz(?:me)? (?:un |una )?(?:pregunta|resumen|analisis)) .{2,})");
    static const QRegularExpression reservada(
        R"(\b(?:contrasena|clave|secreto|numero de cuenta|correo personal|telefono|mi direccion|dato privado|inicia la transmision|empieza a grabar)\b)");
    return !s.contains(reservada) && (consulta.match(s).hasMatch() ||
                                      ((entrada.contains('?') || entrada.contains(QChar(0x00bf))) && s.size() >= 5));
}

inline Orden atajo(const QString &frase, bool nombrado) {
    // The caller has already excluded negations, reported speech and questions.
    const QString s = referencias::normalizar(frase);
    static const QRegularExpression adelante(
        R"(^(?:avanza|adelanta|adelantalo|salta|retrocede|regresa|atrasalo|rebobina|vuelve atras)(?: (?:el |en el )?(?:video|clip))? (.+?) (segundos?|s|minutos?|min)(?: (?:en el |del )?(?:video|clip))?$)");
    static const QRegularExpression atras(R"(^(?:retrocede|regresa|atrasalo|rebobina|vuelve atras)\b)");
    static const QRegularExpression posicion(
        R"(^(?:ve al|salta al|pon el video en el|lleva el video al) (?:minuto )?(\d{1,3}) : (\d{1,2})$)");
    auto m = adelante.match(s);
    if (m.hasMatch()) {
        auto numero = m.captured(1).split(' ');
        int pos = 0;
        int n = numero == QStringList{"un"} ? (++pos, 1) : referencias::numero(numero, pos);
        if (pos != numero.size() || n < 1 || n > 600)
            return {};
        if (m.captured(2).startsWith("min"))
            n *= 60;
        if (n > 600)
            return {};
        return {"salto", QString::number(atras.match(s).hasMatch() ? -n : n)};
    }
    m = posicion.match(s);
    if (m.hasMatch() && m.captured(2).toInt() < 60)
        return {"posicion", QString::number(m.captured(1).toInt() * 60 + m.captured(2).toInt())};

    static const QRegularExpression paso(
        R"(^(?:(?:lee|leamos|pasemos a|muestra|pon|vamos a|dame|ve a) )?(?:el )?(?:(?:versiculo|verso) (anterior|siguiente)|(anterior|siguiente) (?:versiculo|verso))$)");
    static const QRegularExpression concreto(
        R"(^(?:(?:lee|leamos|muestra|pon|vamos al|ve al|dame) )?(?:el )?(?:versiculo|verso) (.+)$)");
    m = paso.match(s);
    if (m.hasMatch() || (nombrado && (s == "anterior" || s == "siguiente")))
        return {"verso", s.contains("anterior") ? "-1" : "+1"};
    m = concreto.match(s);
    if (m.hasMatch()) {
        auto numeros = m.captured(1).split(' ');
        int i = 0;
        int n = referencias::numero(numeros, i);
        if (i == numeros.size() && n >= 1 && n <= 176)
            return {"verso", QString::number(n)};
    }
    if (s == "pon mi camara" || s == "vuelve al estudio" || s == "regresa al estudio" || s == "vuelve a camara" ||
        s == "ponme en pantalla" || s == "quita el video")
        return {"solo", {}};
    if (s == "pon el video conmigo" || s == "muestra el video con mi camara" || s == "pon el video con mi camara" ||
        s == "ponme junto al video" || s == "ponme con el video")
        return {"reaccion", {}};
    if (s == "pon el video completo" || s == "pon el video en grande" || s == "video a pantalla completa" ||
        s == "muestra solo el video")
        return {"video", {}};
    if (s == "pausalo" || s == "detenlo" || s == "para el video" || s == "congela el video")
        return {"pausa", {}};
    if (s == "dale play al video" || s == "continua el video" || s == "que siga el clip" || s == "reanudalo" ||
        s == "sigue con el clip")
        return {"seguir", {}};
    if (s == "marca esto" || s == "marca este momento para un short" || s == "marca un short" ||
        s == "guarda este momento" || s == "guarda el clip")
        return {"marca", {}};
    if (s == "limpia la pantalla" || s == "quita eso de la pantalla" || s == "quita la cita biblica" ||
        s == "quita los graficos" || s == "quita el texto biblico")
        return {"quitar", {}};
    if (s == "sube la musica" || s == "baja la musica" || s == "apaga la musica" || s == "quita la musica" ||
        s == "pon la musica" || s == "pon musica" || s == "pon musica de fondo")
        return interpretar(s);
    if (nombrado) {
        if (s == "para todo" || s == "deten todo" || s == "corta todo")
            return {"detener", {}};
        if (s == "muestra la cita" || s == "pon la cita preparada" || s == "pon el versiculo")
            return {"mostrarCita", {}};
        if (s == "abre el video" || s == "pantalla completa")
            return {"video", {}};
        if (s == "mi camara" || s == "camara")
            return {"solo", {}};
        if (s == "pausa" || s == "para el clip")
            return {"pausa", {}};
        if (s == "dale play" || s == "play" || s == "continua")
            return {"seguir", {}};
        if (s == "marca" || s == "clip")
            return {"marca", {}};
        if (s == "repite la animacion" || s == "vuelve a poner la animacion")
            return {"repetir", {}};
    }
    return {};
}

// Navigate the verified local edition. Never infer a missing verse, cross a
// book boundary or use an edited draft as if it still had a Bible reference.
inline Pasaje navegarPasaje(const QString &ref, const QString &paso, const QString &version) {
    static const QRegularExpression patron(R"(^(.+) (\d{1,3}):(\d{1,3})(?:-(\d{1,3}))? · RV1909$)");
    auto m = patron.match(ref);
    static const referencias::Indice indice;
    const int id = indice.nombres.value(referencias::normalizar(m.captured(1)));
    if (!m.hasMatch() || !id)
        return {{}, {}, "Primero busca una cita, por ejemplo Juan 3:16."};
    int cap = m.captured(2).toInt();
    int inicio = m.captured(3).toInt();
    int fin = m.captured(4).isEmpty() ? inicio : m.captured(4).toInt();
    int n = paso == "-1" ? inicio - 1 : paso == "+1" ? fin + 1 : paso.toInt();
    auto contar = [&](int c) {
        return referencias::capitulo(id,c).size();
    };
    if (paso == "-1" && n == 0) {
        if (cap <= 1 || !(n = contar(--cap)))
            return {{}, {}, "Estás al principio del libro."};
    } else if (paso == "+1" && n > contar(cap)) {
        if (!contar(++cap))
            return {{}, {}, "Estás al final del libro."};
        n = 1;
    }
    return buscar(QString("%1 %2:%3").arg(m.captured(1)).arg(cap).arg(n), version);
}

} // namespace productor
