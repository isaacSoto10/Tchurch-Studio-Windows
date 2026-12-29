# Distribución de Windows

Tchurch Studio Transmisión deriva de [OBS Studio 32.2.2](https://github.com/obsproject/obs-studio/tree/ba2f32bdf791005443988a4955e963663e16b1ed) bajo GPL-2.0 o posterior. Los componentes de terceros conservan sus créditos y licencias. El código del motor y las revisiones de sus submódulos se obtienen con tools/engine.ps1. El parche, las fuentes adicionales y los archivos de construcción están en este repositorio.

La [Reina-Valera 1909](https://ebible.org/Bible/details.php?id=spaRV1909) es de dominio público. El índice incluido se obtiene del [texto VPL](https://ebible.org/Scriptures/spaRV1909_vpl.zip) con tools/bible.py. Identificador SHA-256 del texto utilizado 9d7aff52765d9e67b5d11ff667b6953319af39454ea32c53d6743401720594aa. Se respetan las omisiones de numeración de esta edición.

La instalación incorpora el paquete de ejecución de Microsoft Visual C++ x64 firmado por Microsoft. Se distribuye con su licencia original.

El reconocimiento local utiliza [Vosk API 0.3.45](https://github.com/alphacep/vosk-api) y [vosk-model-small-es-0.42](https://alphacephei.com/vosk/models) de Alpha Cephei, bajo Apache 2.0. El paquete nativo conserva las bibliotecas de ejecución de GCC y Winpthreads de la distribución de Vosk. Sus avisos se encuentran en data/tchurch/legal y el modelo conserva su archivo README.
