# Tchurch Studio Transmisión para Windows

Estudio de escritorio en español para Windows 11 x64, con procesador Intel o AMD.

**[Descargar instalador de Windows](https://github.com/isaacSoto10/Tchurch-Studio-Windows/releases/latest/download/Tchurch-Studio-Setup-x64.exe)** · [Versión ZIP](https://github.com/isaacSoto10/Tchurch-Studio-Windows/releases/latest/download/Tchurch-Studio-Portable-x64.zip) · [Notas y sumas de verificación](https://github.com/isaacSoto10/Tchurch-Studio-Windows/releases/latest)

## Instalar y ensayar

1. Abre **Tchurch-Studio-Setup-x64.exe**. El asistente instala la aplicación, registra **Tchurch Studio Camera** y prepara Visual C++ cuando hace falta. Solicita permisos de administrador. La edición comunitaria se distribuye sin firma de editor. Si Windows bloquea el archivo, comprueba su origen y la suma SHA-256. Mantén las protecciones del equipo activadas.
2. Abre **Tchurch Studio Transmisión** y elige **Grabar sin emitir**. En el editor selecciona **Cámara** y **Micrófono**. Abre **Audio** para revisar tu señal.
3. Cuando el indicador muestre **FUERA DEL AIRE**, pulsa **Grabar** y después **Detener**. Encuentra el resultado en **Inicio** o en la subcarpeta Tchurch Studio de Videos. Puedes hacer esta prueba con los destinos vacíos.

El [recorrido de siete pasos](PRIMEROS-PASOS.txt) está también en el menú Inicio de Windows. Para actualizar, cierra el estudio y las aplicaciones que usen su cámara y vuelve a ejecutar el instalador. La desinstalación conserva los perfiles y las grabaciones del usuario.

Para usar el ZIP, extrae todos los archivos en una carpeta con permisos de escritura y abre **Abrir Tchurch Studio.cmd**. Este modo requiere que ya esté instalado [Visual C++ x64](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist). El registro de la cámara virtual corresponde al instalador. La aplicación puede guardar preferencias y credenciales en tu perfil de Windows.

## La mesa de producción

| Tarea | Dónde se hace |
| --- | --- |
| Preparar una escena | El selector superior cambia la escena. El botón + crea o copia una. Los diseños de debajo del monitor organizan personas y contenido. |
| Presentar archivos | Suelta los archivos en la fila inferior. Al pulsar una tarjeta se muestra en Programa. Al volver a pulsarla se retira. Las flechas avanzan las diapositivas. |
| Elegir una canción | **Música** busca entre las pistas importadas y controla volumen, pausa y repetición. Al retirar una pista se conserva el original. |
| Mostrar un pasaje | En **Productor IA → Biblia** escribe una referencia o un rango breve. Dispones de los 66 libros de la Reina-Valera 1909 sin conexión. |
| Preparar rótulos | En **Gráficos** elige formato, color y duración. Puedes guardar un título o pedir «crea una animación que diga Bienvenidos». |
| Probar el chat | **Chat → Ensayo** carga ejemplos sin publicar. **Mostrar** lleva el comentario a Programa en un clic. |
| Invitar | **Invitar** genera un enlace individual. La tarjeta empieza oculta y silenciada. La sala y el chat privado de invitados se abren en [VDO.Ninja](https://docs.vdo.ninja/guides/how-does-group-chat-work). |
| Hacer un recorte | Marca momentos durante la grabación. En **Inicio → Clips** ajusta inicio, fin y encuadre. Puedes guardar MP4 o una copia rápida MKV. |
| Trabajar con tu cuenta | Abre **Agenda**, **Miembros**, **Webinars** o **Audios** con tus credenciales de Tchurch. Los servicios web requieren internet y los permisos correspondientes. |

Para diapositivas usa PDF. La importación de PPT, PPTX y ODP emplea [LibreOffice](https://www.libreoffice.org/download/download-libreoffice/) cuando está instalado. La presentación se convierte en páginas estáticas.

## Audio

- **Programa** asigna una fuente a la pista 1. La configuración inicial utiliza esta pista en emisión y grabación. La mesa avanzada admite pistas distintas.
- **Oír** controla la escucha local de cada fuente. En **Audio → Salidas** elige tus altavoces o audífonos. El medidor de Programa indica el nivel de la mezcla.
- **Sin audífonos** evita devolver tu voz a los altavoces. Si el micrófono recoge el sonido de las bocinas, baja su volumen. **Con audífonos** permite activar **Oírme**. Si ya te oyes por la interfaz de audio, deja desactivada esa opción.
- Para StreamYard, selecciona **Tchurch Studio Camera** como cámara. Para enviar la mezcla completa, selecciona en **Salidas** la entrada de un cable virtual de audio compatible que ya tengas en Windows y usa la salida del cable como micrófono del navegador. No captures el retorno del navegador en la misma mezcla. Sin cable, puedes elegir el micrófono físico del equipo en el navegador.
- El botón **Audio de aplicación** permite elegir una ventana de Windows. Se comparte el audio de la aplicación elegida. Evita sumar la misma señal desde una captura de escritorio.

## Productor y chat

El reconocimiento de voz usa [Vosk en español](https://alphacephei.com/vosk/models). La escucha comienza al pulsar **Escuchar** una vez. **Solo órdenes** espera la palabra «Productor». **Automático** también interpreta indicaciones de producción en una conversación. Al silenciar el micrófono se detiene la escucha. Para ensayar prueba «Productor, pon fuego», «Productor, pausa el video», «un fuerte aplauso» y «deja de escuchar».

Los controles locales funcionan sin cuenta de OpenAI. Para las consultas editoriales privadas y sugerencias de chat puedes conectar tu propia clave en **Productor IA → Ajustes**. El modelo configurado es [GPT-6.1 Terra](https://developers.openai.com/api/docs/models/gpt-6.1-terra) con razonamiento máximo. Las consultas a la API pueden generar cargos en la cuenta configurada. El programa no gestiona pagos ni recargas.

Para comentarios reales configura la [API de Social Stream Ninja](https://socialstream.ninja/docs/commands) en el navegador del equipo. Deja abierto el chat del evento y pega la sala en **Chat → Conectar**. Las respuestas públicas necesitan un mensaje reciente de YouTube o Facebook y una pestaña de origen identificada. Si el origen es ambiguo, se bloquea el envío. Las respuestas automáticas breves son opcionales, locales, con cuenta regresiva y cancelación. Al desconectar la sala o cerrar el panel se desactivan.

## Emisión y datos

En **Destinos** configura YouTube, Facebook o un servidor RTMP propio. Usa RTMPS cuando esté disponible. Comprueba el evento, el canal y la audiencia directamente en cada plataforma. Selecciona los destinos antes de confirmar **Transmitir**. El indicador de envío del estudio solo comprueba su lado de la conexión.

El instalador parte de una colección vacía. Las escenas, medios, claves de emisión y cuentas de otro equipo no se incluyen. Las conexiones de Tchurch se guardan bajo el usuario de Windows. Protege las carpetas de escenas y los enlaces de invitación. Las claves de OpenAI y las de los destinos creados en el panel de Tchurch se almacenan en el Administrador de credenciales de Windows.

## Compilar

Usa Git, Python 3, PowerShell 7, CMake y Visual Studio 2026 con C++ para escritorio y el SDK de Windows 11. Para generar el instalador también hacen falta NSIS 3, 7-Zip y el paquete de distribución de Visual C++.

~~~powershell
./tools/engine.ps1
./tools/package.ps1
~~~

El script prepara [OBS Studio 32.2.2](https://github.com/obsproject/obs-studio/tree/ba2f32bdf791005443988a4955e963663e16b1ed), comprueba la revisión e integra los cambios de Windows. La compilación requiere internet para descargar dependencias. En GitHub Actions, el flujo manual **Windows x64** instala en un equipo efímero, ejecuta pruebas con material sintético y comprueba la desinstalación.

## Licencia

Código bajo GPL-2.0 o posterior. Tchurch Studio es una adaptación independiente y no está patrocinada por OBS Project. Consulta [licencias y fuentes](NOTICE.md).
