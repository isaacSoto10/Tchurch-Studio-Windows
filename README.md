# Tchurch Studio Transmisión para Windows

Edición de escritorio para Windows 11 de 64 bits en equipos Intel y AMD. El entorno de compilación usa el motor de OBS Studio 32.2.2, Qt y Visual Studio 2026.

En este repositorio se mantienen los cambios para Windows. No contiene perfiles de emisión, credenciales, grabaciones ni bibliotecas personales.

## Construcción

En Windows, con Git, Python 3, PowerShell 7, CMake y Visual Studio 2026 con las herramientas de C++ para escritorio, ejecuta desde la raíz del proyecto

```powershell
./tools/engine.ps1
```

El motor se descarga desde [OBS Studio](https://github.com/obsproject/obs-studio/tree/ba2f32bdf791005443988a4955e963663e16b1ed). Se comprueban la revisión, los submódulos y las dependencias de la plataforma.

## Licencia

Código bajo GPL-2.0 o posterior. Este proyecto es una adaptación independiente y no está patrocinado por OBS Project. Se mantienen las licencias y los créditos de los componentes originales.
