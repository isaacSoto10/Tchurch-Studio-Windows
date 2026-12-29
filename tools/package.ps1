# SPDX-License-Identifier: GPL-2.0-or-later
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$Root = (Resolve-Path "$PSScriptRoot/..").Path
Push-Location $Root
try {
  New-Item -Force -ItemType Directory -Path cache,artifacts | Out-Null
  $dist = (Resolve-Path dist).Path
  $needed = @('bin/64bit/TchurchStudio.exe','bin/64bit/PrepararMedio.exe','bin/64bit/obs.dll','bin/64bit/w32-pthreads.dll','bin/64bit/obs-scripting.dll','bin/64bit/libobs-opengl.dll','bin/64bit/obs-frontend-api.dll','bin/64bit/tls/qschannelbackend.dll','bin/64bit/ChatRelay.exe',
              'data/tchurch/speech/Escucha.exe','data/tchurch/speech/libvosk.dll','data/tchurch/speech/es/am/final.mdl',
              'obs-plugins/64bit/win-dshow.dll','obs-plugins/64bit/win-capture.dll','obs-plugins/64bit/win-wasapi.dll',
              'obs-plugins/64bit/obs-ffmpeg.dll','obs-plugins/64bit/obs-browser.dll','data/tchurch/RV1909.json',
              'data/obs-plugins/win-dshow/obs-virtualcam-module64.dll','data/obs-plugins/win-dshow/obs-virtualcam-module32.dll')
  foreach ($file in $needed) {
    if (!(Test-Path "$dist/$file" -PathType Leaf)) {throw "Falta $file"}
  }
  # The upstream maintenance tools target a different distribution.
  Get-ChildItem "$dist/bin/64bit" -File | Where-Object {$_.Name -in @('updater.exe','obs-update.exe')} | Remove-Item
  Get-ChildItem $dist -Recurse -File | Where-Object {$_.Extension -in @('.pdb','.lib','.exp','.ilk')} | Remove-Item
  Copy-Item LICENSE "$dist/LICENSE.txt" -Force
  Copy-Item README.md "$dist/LEEME.md" -Force
  if (Test-Path "PRIMEROS-PASOS.txt") { Copy-Item PRIMEROS-PASOS.txt "$dist/PRIMEROS-PASOS.txt" -Force }
  if (Test-Path NOTICE.md) {Copy-Item NOTICE.md "$dist/NOTICE.md" -Force}
  $redist = "$Root/cache/vc_redist.x64.exe"
  if (!(Test-Path $redist)) {
    $local = Get-ChildItem "C:/Program Files/Microsoft Visual Studio/*/*/VC/Redist/MSVC/*/vc_redist.x64.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
    if ($local) { Copy-Item $local.FullName $redist }
    else { Invoke-WebRequest 'https://aka.ms/vc14/vc_redist.x64.exe' -OutFile $redist }
  }
  $sig = Get-AuthenticodeSignature $redist
  if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'CN=Microsoft Corporation,') {
    throw 'Firma de Microsoft no válida para el componente de Visual C++.'
  }
  $nsis = "${env:ProgramFiles(x86)}\NSIS\makensis.exe"
  if (!(Test-Path $nsis)) {
    if (!$env:GITHUB_ACTIONS) {throw 'Instala NSIS 3 para generar el instalador.'}
    choco install nsis --yes --no-progress
  }
  $files = @('SetOutPath "$TEMP"')
  foreach ($item in Get-ChildItem $dist -File -Recurse -Force) {
    $relative = [IO.Path]::GetRelativePath($dist, $item.FullName).Replace('$','$$')
    $files += 'Delete /REBOOTOK "$INSTDIR\' + $relative + '"'
  }
  foreach ($item in Get-ChildItem $dist -Directory -Recurse -Force | Sort-Object {$_.FullName.Length} -Descending) {
    $relative = [IO.Path]::GetRelativePath($dist, $item.FullName).Replace('$','$$')
    $files += 'RMDir /REBOOTOK "$INSTDIR\' + $relative + '"'
  }
  $files | Set-Content cache/files.nsh -Encoding utf8BOM
  & $nsis /V2 /INPUTCHARSET UTF8 installer/Studio.nsi
  Get-Item artifacts/*.exe | Select-Object Name,Length
  $archive = "$Root/artifacts/Tchurch-Studio-Portable-x64.zip"
  if (Test-Path $archive) {Remove-Item $archive}
  Push-Location $dist
  try {
    Set-Content portable_mode.txt -Value '' -Encoding ascii
    Set-Content 'Abrir Tchurch Studio.cmd' -Value '@echo off','cd /d "%~dp0bin\64bit"','start "" "TchurchStudio.exe" --portable' -Encoding ascii
    7z a -tzip -mx=5 -bso0 -bsp0 $archive '.\*'
  } finally {
    Remove-Item portable_mode.txt,'Abrir Tchurch Studio.cmd' -ErrorAction SilentlyContinue
    Pop-Location
  }
  Get-FileHash artifacts/*.exe,artifacts/*.zip -Algorithm SHA256 | ForEach-Object {
    $_.Hash.ToLowerInvariant() + '  ' + [IO.Path]::GetFileName($_.Path)
  } | Set-Content artifacts/SHA256SUMS.txt -Encoding ascii
} finally {Pop-Location}
