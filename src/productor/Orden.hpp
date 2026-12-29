// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QtCore/QRegularExpression>
#include <QtCore/QString>

namespace productor {

struct Orden {
    QString accion, argumento;
};

inline Orden interpretar(const QString &entrada) {
    QString original = entrada.trimmed();
    // One host instruction per utterance. Never interpret quoted/reported speech as a cue.
    static const QRegularExpression unsafeText(QStringLiteral("[\\r\\n;“”‘’«»\"`'<>]"));
    if (original.isEmpty() || original.size() > 300 || original.contains(unsafeText))
        return {};

    static const QRegularExpression vocative(
        QStringLiteral(
            "^(?:(?:oye|ey),?\\s+)?(?:productor(?:a)?|director(?:a)?|asistente|copiloto|coanfitri[oó]n|ia)[,:]?\\s+"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression please(QStringLiteral("^por favor,?\\s+|,?\\s+por favor[.!]?$"),
                                           QRegularExpression::CaseInsensitiveOption);
    original.remove(vocative);
    original.remove(please);
    original = original.trimmed();
    const bool interrogative = original.contains(QChar(0x00bf)) || original.contains('?');
    QString key = original.normalized(QString::NormalizationForm_D).toLower();
    static const QRegularExpression accents(QStringLiteral("\\p{M}+"));
    static const QRegularExpression terminal(QStringLiteral("^[¡¿]+|[.,!?]+$"));
    key.remove(accents);
    key.remove(terminal);
    key = key.simplified();

    static const QRegularExpression forbidden(QStringLiteral(
        R"(\b(?:no|nunca|jamas|tampoco|canceles|chat dice|chat pide|alguien dice|comentario dice)\b|(?:^|\s)(?:y (?:luego |despues )?|despues )(?:pon|muestra|activa|inicia|graba|lee|corta|quita|crea|reproduce|lanza)\b)"));
    if (key.isEmpty() || key.contains(forbidden))
        return {};

    static const QRegularExpression ask(QStringLiteral(
        R"(^(?:que (?:es|significa|opinas|piensas|dice|diferencia|podemos|podria|responderias|respondo)|como (?:explicarias|explico|respondo|podemos|se)|por que|cual(?:es)? (?:es|son)|quien (?:es|fue)|explicame|respondeme|dime que|ayudame a responder)\b.{1,210}$)"));
    if (key.contains(ask))
        return {QStringLiteral("pregunta"), original};
    if (interrogative)
        return {};

    // Match a whole imperative or a short button label, never text embedded in a discussion.
    struct Exact {
        const char *action;
        QRegularExpression expression;
    };
    static const Exact exact[] = {
        {"entrada",
         QRegularExpression(
             "^(?:(?:pon|inicia|abre|lanza|activa) (?:la |el )?)?(?:intro|entrada|apertura)(?: automatica)?$")},
        {"lanzar", QRegularExpression("^(?:lanza|muestra|pon|activa) (?:la )?animacion(?: preparada)?$")},
        {"guardar", QRegularExpression("^guarda (?:la )?animacion$")},
        {"cuenta", QRegularExpression("^(?:(?:pon|activa|inicia) (?:la )?)?cuenta (?:regresiva|atras)$")},
        {"ondas", QRegularExpression("^(?:(?:pon|activa|lanza) (?:las )?)?ondas$")},
        {"fuego", QRegularExpression("^(?:(?:pon|activa|lanza) (?:el )?)?fuego$")},
        {"robot",
         QRegularExpression("^(?:(?:pon|lanza|activa|muestra|saca) (?:el |al )?)?robot(?: (?:ia|saludando))?$")},
        {"confeti", QRegularExpression("^(?:(?:pon|lanza|activa|muestra|tira) (?:el )?)?confett?i$")},
        {"quitar", QRegularExpression("^(?:quitar|(?:quita|retira|oculta|limpia) (?:el |la "
                                      ")?(?:efecto|animacion|grafico|rotulo|overlay|versiculo|cita|texto))$")},
        {"solo", QRegularExpression(
                     "^(?:solo|(?:camara|anfitrion) sol[oa]|solo (?:yo|el anfitrion|mi camara)|(?:vuelve|regresa) a "
                     "(?:mi|mi camara|la camara|la camara principal)|(?:ponme|dejame) solo)$")},
        {"reaccion", QRegularExpression("^(?:(?:pon|activa) (?:la |el )?)?(?:reaccion|modo reaccion|camara "
                                        "(?:y|mas|con|[+]) (?:el )?video|video con (?:mi |la )?camara)$")},
        {"video",
         QRegularExpression("^(?:(?:pon|muestra|reproduce) (?:el )?)?video(?: (?:a |en )?pantalla completa)?$")},
        {"pausa", QRegularExpression("^(?:pausa|pausar|deten)(?: (?:el )?video)?$")},
        {"seguir", QRegularExpression("^(?:seguir|sigue|continua|reanuda|reanudar)(?: (?:con )?(?:el )?video)?$")},
        {"reiniciar", QRegularExpression("^(?:reiniciar|reinicia|vuelve a empezar)(?: (?:el )?video)?$")},
        {"musica", QRegularExpression("^(?:(?:pon|activa|reproduce|inicia) (?:la )?)?musica(?: de fondo)?$")},
        {"silencio",
         QRegularExpression("^(?:silencio|(?:silencia|para|deten|apaga|quita|pausa) (?:la )?musica(?: de fondo)?)$")},
        {"subir", QRegularExpression("^(?:subir|sube (?:el volumen (?:de )?)?(?:la )?musica|musica mas alta)$")},
        {"bajar", QRegularExpression("^(?:bajar|baja (?:el volumen (?:de )?)?(?:la )?musica|musica mas baja)$")},
        {"marca", QRegularExpression("^(?:marca|(?:marca|marcar|guarda) (?:un |el |este )?(?:clip|momento))$")},
        {"mostrar",
         QRegularExpression(
             "^(?:mostrar|(?:muestra|pon) (?:lo preparado|la (?:escena|cita|nota|respuesta) preparada))$")},
        {"leer", QRegularExpression("^(?:leer|lee(?: (?:lo preparado|la (?:nota|respuesta)(?: preparada)?))?)$")},
        {"cortar", QRegularExpression("^(?:cortar|corta(?: (?:la )?(?:voz|ia|respuesta))?|deja de hablar)$")},
        {"proponer",
         QRegularExpression(
             "^(?:proponer|propon(?: (?:algo|una (?:idea|respuesta|sugerencia)))?|dame una sugerencia)$")}};
    for (const auto &rule : exact) {
        if (rule.expression.match(key).hasMatch())
            return {QString::fromLatin1(rule.action), {}};
    }

    static const QRegularExpression create(
        QStringLiteral(
            R"(^(?:crea|crear|prepara|genera|diseña)\s+(?:una?\s+)?(?:animaci[oó]n|efecto|gr[aá]fico)(?:\s*[:,]\s*|\s+(?:(?:de|con|para)\s+)?)(.+)$)"),
        QRegularExpression::CaseInsensitiveOption);
    const auto brief = create.match(original);
    if (brief.hasMatch() && brief.captured(1).trimmed().size() >= 3)
        return {QStringLiteral("crear"), brief.captured(1).trimmed()};

    static const QRegularExpression verse(QStringLiteral(
        R"(^(?:(?:pon|muestra|busca|prepara|cita|lee) (?:el (?:versiculo|texto|pasaje) (?:de )?)?)?(?:[1-3] ?)?(?:genesis|exodo|levitico|numeros|deuteronomio|josue|jueces|rut|samuel|reyes|cronicas|esdras|nehemias|ester|job|salmos?|proverbios|eclesiastes|cantares|isaias|jeremias|lamentaciones|ezequiel|daniel|oseas|joel|amos|abdias|jonas|miqueas|nahum|habacuc|sofonias|hageo|zacarias|malaquias|mateo|marcos|lucas|juan|hechos|romanos|corintios|galatas|efesios|filipenses|colosenses|tesalonicenses|timoteo|tito|filemon|hebreos|santiago|pedro|judas|apocalipsis) (?:capitulo )?\d{1,3}(?::\s*|,\s*| (?:versiculo )?)\d{1,3}(?:(?:\s*[-–]\s*| al )\d{1,3})?$)"));
    if (verse.match(key).hasMatch())
        return {QStringLiteral("cita"), original};
    return {};
}

} // namespace productor
