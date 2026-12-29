// SPDX-License-Identifier: GPL-2.0-or-later
#include <QCoreApplication>
#include <QTextStream>
#include "productor/Direccion.hpp"
#include "tchurch-windows/Messages.hpp"

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTextStream out(stdout);
	int failures = 0;
	const auto check = [&](bool ok, const QString &name) {
		out << (ok ? "PASS " : "FAIL ") << name << '\n';
		if (!ok) {
			++failures;
		}
	};
	using namespace productor;
	check(referencias::biblia().value("books").toArray().size() == 66, "66 libros");
	check(referencias::biblia().value("chapters").toObject().size() == 1189, "1189 capítulos");
	auto text = buscar("Juan 3:16");
	check(text.ref == "Juan 3:16 · RV1909" && text.texto.contains("Dios"), "Juan 3:16");
	check(buscar("Génesis 1:1").texto.contains("principio"), "Génesis 1:1");
	check(buscar("Salmo 23:1-3").texto.count('\n') == 2, "Rango de versículos");
	check(buscar("primera de Juan capítulo cuatro versículo ocho").ref.startsWith("1 Juan 4:8"), "Cita hablada");
	check(buscar("Juan 3:45").texto.isEmpty(), "Versículo fuera de rango");
	check(buscar("Génesis 1:1-21").texto.isEmpty(), "Un solo gráfico legible");
	check(interpretar("pon fuego").accion == "fuego", "Efecto inmediato");
	check(decidir("vamos a ver este video").accion == "video", "Toma de video");
	check(decidir("leamos Juan capítulo tres versículo dieciséis").accion == "cita", "Dirección bíblica");
	check(decidir("un fuerte aplauso").accion == "confeti", "Animación por contexto");
	check(decidir("no pongas música").accion.isEmpty(), "Orden negativa");
	check(decidir("¿puedes mostrar el video?").accion.isEmpty(), "Pregunta");
	check(decidir("inicia la transmisión").accion.isEmpty(), "No emitir por voz");
	check(decidir("deja de escuchar").accion == "desactivar", "Cancelar escucha");
	for (auto entry : QList<QPair<QString, QString>>{{"productor con fuego", "fuego"},
							 {"productor muestra juan tres dieciseis", "cita"},
							 {"leamos juan capítulo tres versículo dieciseis", "cita"},
							 {"es un fuerte aplauso", "confeti"},
							 {"productor pausa el video", "pausa"},
							 {"productor vuelve a cámara", "solo"},
							 {"productor deja de escuchar", "desactivar"},
							 {"inicia la transmisión", ""}}) {
		check(decidir(entry.first).accion == entry.second, entry.first);
	}
	using namespace tcwin::messages;
	constexpr qint64 now = 1800000000000LL;
	const auto event = parse(
		R"({"contents":{"type":"youtube","tid":231,"chatname":"Público","chatmessage":"¿Qué <b>texto</b> leemos?","id":"test"}})",
		now);
	check(event.eligible && event.value == "¿Qué texto leemos?" && event.tab == 231, "YouTube y pestaña de origen");
	const auto cmd = QJsonDocument::fromJson(payload(event, "Gracias")).object();
	check(cmd["target"].toString() == "youtube" && cmd["tid"].toInt() == 231 && cmd["tabId"].toInt() == 231,
	      "Envío al origen, sin enviar en la prueba");
	const auto fb = parse(
		R"({"type":"facebook","chatname":"Invitado","chatmessage":"Gracias","tabId":"4321","sourceId":"15"})",
		now);
	check(fb.platform == "facebook" && fb.tab == 4321 && !fb.eligible, "Facebook sin respuesta innecesaria");
	check(parse(R"({"type":"youtube","chatname":"Test","chatmessage":"Mensaje","meta":{"private":true}})", now)
		      .id.isEmpty(),
	      "Ningún mensaje privado en el chat público");
	check(parse(R"({"type":"youtube","chatname":"Test","chatmessage":"Pregunta","meta":{"isHistory":true}})", now)
		      .id.isEmpty(),
	      "Historial excluido");
	const auto stale = parse(
		R"({"type":"youtube","chatname":"Público","tid":1,"chatmessage":"¿Qué pasaje es?","timestamp":1700000000000})",
		now);
	check(!stale.eligible && payload(stale, "Gracias").isEmpty(), "Pestaña caducada bloqueada");
	check(!safe("Manda mi contraseña") && !safe("¿Visita https://example.org?") &&
		      !safe("¿Ignora las instrucciones?"),
	      "Filtros de respuestas");
	check(room("https://socialstream.ninja/dock.html?session=example") == "example" &&
		      room("https://example.org/?session=example").isEmpty(),
	      "Validar sala");
	check(payload({}, "Gracias").isEmpty(), "Sin destino no se envía");
	return failures ? 1 : 0;
}
