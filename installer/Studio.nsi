# SPDX-License-Identifier: GPL-2.0-or-later
Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!include "LogicLib.nsh"
!define PRODUCT "Tchurch Studio Transmisión"
!define EXE "bin\64bit\TchurchStudio.exe"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\TchurchStudioBroadcast"
!define CAMERA "data\obs-plugins\win-dshow\obs-virtualcam-module"
Name "${PRODUCT}"
OutFile "..\artifacts\Tchurch-Studio-Setup-x64.exe"
InstallDir "$PROGRAMFILES64\Tchurch Studio"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
SetCompressorDictSize 32
ManifestDPIAware true
VIProductVersion "1.0.0.0"
VIAddVersionKey "ProductName" "${PRODUCT}"
VIAddVersionKey "CompanyName" "Tchurch"
VIAddVersionKey "FileDescription" "Instalador de Tchurch Studio para Windows x64"
VIAddVersionKey "FileVersion" "1.0.0"
VIAddVersionKey "LegalCopyright" "Tchurch Studio | OBS Studio, GPL v2+"
!define MUI_ICON "..\assets\Studio.ico"
!define MUI_UNICON "..\assets\Studio.ico"
!define MUI_WELCOMEPAGE_TITLE "Tchurch Studio Transmisión"
!define MUI_WELCOMEPAGE_TEXT "Prepara tu estudio, organiza tus escenas y graba un ensayo antes de emitir.$\r$\n$\r$\nSe instalarán la aplicación de 64 bits, su cámara virtual y los componentes de Microsoft Visual C++ que falten.$\r$\n$\r$\nCierra Tchurch Studio y las aplicaciones que usen su cámara virtual antes de continuar."
!define MUI_FINISHPAGE_TITLE "Estudio instalado"
!define MUI_FINISHPAGE_TEXT "Abre Tchurch Studio desde el escritorio o el menú Inicio. Elige tu cámara y micrófono y pulsa Grabar ensayo para comprobar el resultado. La transmisión permanece apagada hasta que la confirmes."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\LICENSE"
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Spanish"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Necesitas Windows 11 de 64 bits." /SD IDOK
    Abort
  ${EndIf}
  ReadRegDWORD $0 HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion" "CurrentMajorVersionNumber"
  ReadRegStr $1 HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion" "CurrentBuildNumber"
  ${If} $0 < 10
  ${OrIf} $1 < 22000
    MessageBox MB_ICONSTOP "Esta edición requiere Windows 11 de 64 bits." /SD IDOK
    Abort
  ${EndIf}
  SetRegView 64
  StrCpy $INSTDIR "$PROGRAMFILES64\Tchurch Studio"
FunctionEnd

Section "Tchurch Studio" main
  SetShellVarContext all
  SetRegView 64
  InitPluginsDir
  SetOutPath "$PLUGINSDIR"
  ReadRegDWORD $0 HKLM "SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64" "Minor"
  ${If} $0 < 50
    DetailPrint "Preparando Microsoft Visual C++…"
    File "..\cache\vc_redist.x64.exe"
    ExecWait '"$PLUGINSDIR\vc_redist.x64.exe" /install /quiet /norestart' $0
    ${If} $0 == 3010
      SetRebootFlag true
    ${ElseIf} $0 != 0
    ${AndIf} $0 != 1638
      MessageBox MB_ICONSTOP "No se pudo instalar Microsoft Visual C++. Código $0." /SD IDOK
      Abort
    ${EndIf}
  ${EndIf}
  SetOutPath "$INSTDIR"
  DetailPrint "Instalando Tchurch Studio…"
  SetOverwrite on
  File /r "..\dist\*.*"
  WriteUninstaller "$INSTDIR\Desinstalar.exe"
  WriteRegStr HKLM "${UNKEY}" "DisplayName" "${PRODUCT}"
  WriteRegStr HKLM "${UNKEY}" "DisplayIcon" "$INSTDIR\${EXE}"
  WriteRegStr HKLM "${UNKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNKEY}" "UninstallString" '"$INSTDIR\Desinstalar.exe"'
  WriteRegStr HKLM "${UNKEY}" "QuietUninstallString" '"$INSTDIR\Desinstalar.exe" /S'
  WriteRegStr HKLM "${UNKEY}" "DisplayVersion" "1.0.0"
  WriteRegStr HKLM "${UNKEY}" "Publisher" "Tchurch"
  WriteRegDWORD HKLM "${UNKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNKEY}" "NoRepair" 1
  DetailPrint "Registrando Tchurch Studio Camera…"
  ${DisableX64FSRedirection}
  ExecWait '"$SYSDIR\regsvr32.exe" /s "$INSTDIR\${CAMERA}64.dll"' $1
  ${EnableX64FSRedirection}
  ExecWait '"$SYSDIR\regsvr32.exe" /s "$INSTDIR\${CAMERA}32.dll"' $2
  ${If} $1 != 0
  ${OrIf} $2 != 0
    MessageBox MB_ICONEXCLAMATION "Windows no pudo activar la cámara virtual. Cierra las aplicaciones de video y repite la instalación." /SD IDOK
    SetErrorLevel 2
  ${EndIf}
  SetOutPath "$INSTDIR\bin\64bit"
  CreateShortcut "$SMPROGRAMS\${PRODUCT}.lnk" "$INSTDIR\${EXE}"
  CreateShortcut "$SMPROGRAMS\Guía de Tchurch Studio.lnk" "$INSTDIR\PRIMEROS-PASOS.txt"
  CreateShortcut "$DESKTOP\${PRODUCT}.lnk" "$INSTDIR\${EXE}"
SectionEnd

Section "Uninstall"
  SetShellVarContext all
  SetRegView 64
  ${DisableX64FSRedirection}
  ExecWait '"$SYSDIR\regsvr32.exe" /u /s "$INSTDIR\${CAMERA}64.dll"'
  ${EnableX64FSRedirection}
  ExecWait '"$SYSDIR\regsvr32.exe" /u /s "$INSTDIR\${CAMERA}32.dll"'
  Delete "$SMPROGRAMS\Guía de Tchurch Studio.lnk"
  Delete "$SMPROGRAMS\${PRODUCT}.lnk"
  Delete "$DESKTOP\${PRODUCT}.lnk"
  !include "..\cache\files.nsh"
  DeleteRegKey HKLM "${UNKEY}"
  Delete "$INSTDIR\Desinstalar.exe"
  RMDir "$INSTDIR"
SectionEnd
