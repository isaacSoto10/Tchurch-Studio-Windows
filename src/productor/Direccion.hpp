// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Atajos.hpp"
#include "Referencias.hpp"

namespace productor {

struct Decision {
    QString accion;
    QString titulo;
    QString texto;
};

// The caller supplies an isolated host transcript. This grammar does not identify the speaker.
inline Decision decidir(const QString &frase, const QString &version = "RV1909") {
    static const QRegularExpression quoted(QStringLiteral("[¿?;“”‘’«»\"`'<>\\r\\n]"));
    if (frase.isEmpty() || frase.size() > 240 || frase.contains(quoted))
        return {};

    QString cue = referencias::normalizar(frase);
    // A host can continue directly from the number into the quoted verse.
    static const QRegularExpression lectura(
        R"( (?:porque de tal manera|de tal manera amo|que dice asi|en el principio era|la palabra dice asi|dice asi|el texto dice|nos dice que)\b)");
    auto comienzo = lectura.match(cue);
    if (comienzo.hasMatch()) {
        auto antes = cue.left(comienzo.capturedStart());
        if (!buscar(antes, version).texto.isEmpty() &&
            !cue.mid(comienzo.capturedStart()).contains(QRegularExpression("[0-9:]")))
            cue = antes;
    }
    static const QRegularExpression notACue(QStringLiteral(
        R"(\b(?:no|nunca|jamas|tampoco|quizas?|quiza|tal vez|a lo mejor|si acaso|supongamos|hipoteticamente|chat|comentario|en el video (?:se|dice|pide)|el video (?:dice|pide)|pidieron|dijeron|dijiste|dijo|decia|dicen|escribio|escribieron|pregunto|pidio|segun|grabar|graba|grabacion|transmitir|transmision|emision|streaming)\b)"));
    if (cue.contains(notACue))
        return {};

    static const QRegularExpression wake(QStringLiteral(
        R"(^(?:(?:oye|ey) )?(?:productor(?:a)?|director(?:a)?|asistente|copiloto|coanfitrion|ia|gpt|copresentador)(?: :)? )"));
    const auto invocation = wake.match(cue);
    const bool addressed = invocation.hasMatch();
    if (addressed)
        cue.remove(0, invocation.capturedLength());
    static const QRegularExpression courtesy(QStringLiteral(R"(^por favor | por favor$)"));
    cue.remove(courtesy);
    static const QRegularExpression transition(
        QStringLiteral(R"(^(?:(?:bueno|bien|muy bien|listo|hermanos|amigos) )?(?:(?:y )?ahora(?: si)? )?)"));
    cue.remove(transition);

    // Observed ASR substitutions are accepted only in complete, unambiguous constructions.
    if (addressed && cue == "con el robot")
        return {"robot", {}, {}};

    if (addressed && (cue == "con fuego" || cue == "con el fuego"))
        return {"fuego", {}, {}};
    if (cue == "es un fuerte aplauso") return {"confeti", {}, {}};

    struct Regla {
        const char *accion;
        QRegularExpression patron;
    };
    static const Regla naturales[] = {
        {"desactivar",
         QRegularExpression(
             "^(?:(?:desactiva|apaga|deten) (?:el |la )?(?:director(?: automatico)?|direccion automatica|modo "
             "automatico|piloto automatico)|(?:pasa|volvamos) a (?:modo |control )manual|deja de escuchar|apaga el "
             "microfono del productor|desactiva (?:el modo )?manos libres)$")},
        {"solo",
         QRegularExpression("^(?:(?:ya |bueno )?(?:vimos (?:el|este) (?:clip|video)|termino el (?:clip|video)|eso es "
                            "todo por ahora)|(?:vuelvan|regresen|vuelveme|regresame) (?:al estudio|a "
                            "(?:mi|camara))|(?:de vuelta|estamos de vuelta) (?:en el|al) estudio)$")},
        {"pausa",
         QRegularExpression("^(?:hasta ahi|un momento ahi|vamos a detenernos (?:aqui|ahi)|ahi me detengo|paremos "
                            "(?:aqui|ahi)|quiero comentar (?:eso|esto)|quiero responder a (?:eso|esto))$")},
        {"seguir", QRegularExpression("^(?:veamos (?:un poco )?mas|sigamos escuchando|continuemos con (?:el video|la "
                                      "reaccion)|escuchemos el resto)$")},
        {"video", QRegularExpression(
                      "^(?:les (?:voy a mostrar|quiero mostrar) (?:este|el) (?:video|clip)|presten atencion (?:al "
                      "video|a la pantalla)|vamos a escuchar (?:este|el) (?:video|clip)|escuchemos lo que dice)$")},
        {"robot", QRegularExpression("^(?:muy buenas noches a todos|bienvenidos (?:todos )?al programa|un "
                                     "saludo a toda la audiencia)$")},
        {"solo", QRegularExpression(
                     "^(?:(?:volvamos|regresemos|regresamos|volvemos) al estudio|(?:dejenme|dejame|ponme) (?:a mi "
                     ")?solo|(?:volvamos|regresemos|volvemos) a (?:mi|(?:la )?camara(?: principal)?)|ya lo vimos)$")},
        {"video", QRegularExpression("^(?:(?:vamos a ver|veamos|miremos|fijense en|miren|volvamos a ver) (?:el|este) "
                                     "(?:video|clip)|(?:fijense en|miren|vean) la pantalla|fijense en "
                                     "esto|(?:vamos|volvamos|regresemos) al (?:video|clip))$")},
        {"reaccion", QRegularExpression("^(?:vamos a reaccionar (?:a este|al) (?:video|clip)|veamos (?:el|este) "
                                        "video (?:juntos|con mi camara)|pongamos mi camara junto al video)$")},
        {"pausa", QRegularExpression("^(?:pausemos (?:el|este) (?:video|clip)|hagamos una pausa(?: en el "
                                     "video)?|paremos el video aqui|pausa (?:el )?video (?:ahi|aqui))$")},
        {"seguir", QRegularExpression(
                       "^(?:(?:sigamos|continuemos) (?:con |viendo )(?:el|este) (?:video|clip)|que siga el video)$")},
        {"robot",
         QRegularExpression(
             "^(?:saluda (?:a la audiencia|al publico|a todos)|(?:que (?:nos )?salude|un saludo de) el robot)$")},
        {"confeti",
         QRegularExpression("^(?:(?:un|demos un|denle un) (?:fuerte )?aplauso(?: para (?:[a-z]+ ){0,3}[a-z]+)?)$")},
        {"cuenta", QRegularExpression("^(?:comencemos|empecemos|arranquemos) (?:con )?la cuenta (?:regresiva|atras)$")},
        {"entrada", QRegularExpression("^(?:vamos con la (?:entrada|intro)|arranquemos con la (?:intro|apertura))$")},
        {"marca", QRegularExpression("^(?:marquemos este momento|esto merece un clip)$")}};
    for (const auto &regla : naturales)
        if (regla.patron.match(cue).hasMatch())
            return {QString::fromLatin1(regla.accion), {}, {}};

    const auto extra = atajo(cue, addressed);
    if (!extra.accion.isEmpty())
        return {extra.accion, extra.argumento, {}};

    // An unaddressed bare word such as "solo" or "entrada" also occurs in ordinary speech.
    static const QRegularExpression verb(QStringLiteral(
        R"(^(?:pon|lanza|muestra|saca|activa|inicia|abre|quita|retira|oculta|limpia|pausa|deten|reanuda|continua|sigue|reproduce|tira|marca|guarda|vuelve|regresa) )"));
    if (addressed || verb.match(cue).hasMatch()) {
        const auto command = interpretar(cue);
        static const QStringList permitidas{"solo",  "reaccion", "video",  "pausa",   "seguir",
                                            "robot", "confeti", "fuego",
                                            "ondas", "cuenta",   "quitar", "entrada", "marca"};
        static const QStringList explicitas{"musica", "silencio", "subir", "bajar", "reiniciar", "lanzar", "cortar"};
        if (addressed && explicitas.contains(command.accion))
            return {command.accion, {}, {}};
        if (permitidas.contains(command.accion))
            return {command.accion, {}, {}};
    }

    // Require a named book directly after a citation lead-in, or at the beginning of the utterance.
    static const QRegularExpression lead(QStringLiteral(
        R"(^(?:como (?:vemos|leemos|dice|esta escrito) en|como dice|esto (?:lo )?(?:vemos|leemos|dice) en|la palabra de dios dice en|el apostol pablo (?:nos )?dice en|(?:abran|abran sus biblias|busquemos|acompanenme|miren|fijense|lean|lean conmigo|permiteme leer) (?:en|a)|(?:la biblia|la escritura) dice en|(?:leamos|veamos|vamos a leer|abramos|vayamos)(?: en| a)?|(?:pon|ponme|muestra|muestrame|proyecta|lee|busca|cita)(?: en pantalla)?(?: el (?:pasaje|versiculo|texto) de)?|en) )"));
    cue.remove(lead);
    static const referencias::Indice indice;
    const auto words = cue.split(' ', Qt::SkipEmptyParts);
    if (words.isEmpty())
        return {};
    int start = 0;
    static const QRegularExpression ordinal(QStringLiteral(R"(^(?:primera?|segund[oa]|tercera?|[123])$)"));
    if (ordinal.match(words.first()).hasMatch()) {
        start++;
        if (words.value(start) == "carta" || words.value(start) == "epistola")
            start++;
        if (words.value(start) == "de" || words.value(start) == "a")
            start++;
        if (words.value(start) == "los")
            start++;
    }
    int finLibro = 0;
    if (start && start < words.size()) {
        const auto first = words.first();
        const auto digit = first.startsWith("prim")  ? QString("1")
                           : first.startsWith("seg") ? QString("2")
                           : first.startsWith("ter") ? QString("3")
                                                     : first;
        if (indice.nombres.contains(digit + " " + words.value(start)))
            finLibro = start + 1;
        else
            return {};
    }
    for (int len = 1; len <= 4 && len <= words.size() - start; ++len)
        if (indice.nombres.contains(words.mid(start, len).join(' ')))
            finLibro = start + len;
    if (!finLibro)
        return {};
    // Reject alternative references and unfinished ranges even when a valid verse precedes them.
    static const QRegularExpression doubtful(QStringLiteral(
        R"(\b(?:o|tal|creo|posiblemente|probablemente|supongo|me parece|capaz|no recuerdo|mas o menos)\b|\b(?:hasta|al|a|y|versiculos?|versos?)$)"));
    if (cue.contains(doubtful))
        return {};
    // Separate a following exposition from the reference. Some plain words (e.g. "amó")
    // coincide with book abbreviations after ASR normalization.
    static const QRegularExpression prose(QStringLiteral(
        R"( (?:dios |nos (?:dice|recuerda|muestra|habla)|podemos ver|aprendemos|leemos que|el texto |vemos que|la escritura |encontramos ))"));
    const auto exposition = prose.match(cue);
    if (exposition.hasMatch()) {
        const auto tail = cue.mid(exposition.capturedStart());
        if (tail.contains(QRegularExpression("[0-9:]")))
            return {};
        const auto tailWords = tail.split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < tailWords.size(); ++i) {
            int next = i;
            if (referencias::numero(tailWords, next) >= 0)
                return {};
        }
        cue.truncate(exposition.capturedStart());
    }
    // An unexpected token inside a purported reference could be a correction, an approximation
    // or a second intent. Do not publish its valid numeric prefix.
    const auto referenceWords = cue.split(' ', Qt::SkipEmptyParts);
    static const QStringList syntax{"capitulo", "cap", ":", "del", "versiculo", "versiculos", "verso",
                                    "versos",   "v",   "-", "al",  "hasta",     "a",          "el"};
    for (int i = finLibro; i < referenceWords.size();) {
        if (syntax.contains(referenceWords.at(i))) {
            ++i;
            continue;
        }
        if (referencias::numero(referenceWords, i) < 0)
            return {};
    }
    const auto pasaje = buscar(cue, version);
    if (pasaje.ref.isEmpty() || pasaje.texto.isEmpty() || !pasaje.error.isEmpty())
        return {};
    return {"cita", pasaje.ref, pasaje.texto};
}

} // namespace productor
