# SPDX-License-Identifier: GPL-2.0-or-later
[CmdletBinding()]
param([switch]$ConfigureOnly)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$Root = (Resolve-Path "$PSScriptRoot/..").Path
$Src = Join-Path $Root .engine
$pin = 'ba2f32bdf791005443988a4955e963663e16b1ed'
if (!(Test-Path "$Src/.git")) {
  git -c core.longpaths=true clone --depth 1 --branch 32.2.2 --no-checkout https://github.com/obsproject/obs-studio.git $Src
  git -C $Src -c core.autocrlf=false checkout --detach $pin
}
if ((git -C $Src rev-parse HEAD) -ne $pin) {throw 'La revisión del motor no coincide.'}
git -C $Src -c core.autocrlf=false -c core.longpaths=true submodule update --init --recursive --depth 1 --jobs 4
python "$Root/tools/prepare.py" "$Src"
Push-Location $Src
try {
  cmake --version
  $qa = if ($env:GITHUB_ACTIONS -eq "true") {"ON"} else {"OFF"}
  cmake --preset windows-x64 "-DTCHURCH_VALIDATE=$qa" -DCMAKE_COMPILE_WARNING_AS_ERROR=OFF -DENABLE_WHATSNEW=OFF -DVIRTUALCAM_GUID:STRING=37D8A790-39EA-4AB6-8BA0-F2F15F76E7F2
  if (!$ConfigureOnly) {
    cmake --build --preset windows-x64 --config Release --target PrepararMedio Escucha ChatRelay --parallel 4 -- /nologo /verbosity:minimal
    cmake --build --preset windows-x64 --config Release --parallel 4 -- /nologo /verbosity:minimal
    cmake --install build_x64 --prefix "$Root/dist" --config Release --component Runtime
    $tls = Get-ChildItem "$Src/.deps" -Recurse -File -Filter 'qschannelbackend.dll' | Where-Object { $_.FullName -match 'qt6-.*-x64' } | Select-Object -First 1
    if (!$tls) {throw 'Falta la biblioteca de conexión segura de Qt para Windows.'}
    New-Item -ItemType Directory -Force "$Root/dist/bin/64bit/tls" | Out-Null
    Copy-Item $tls.FullName "$Root/dist/bin/64bit/tls/qschannelbackend.dll" -Force
    $legal = "$Root/dist/data/tchurch/legal"
    foreach ($dep in Get-ChildItem "$Src/.deps" -Directory) {
      if (Test-Path "$dep/licenses") {
        Copy-Item "$dep/licenses" "$legal/$($dep.Name)" -Recurse -Force
      }
      if ($dep.Name -like 'cef*' -and (Test-Path "$dep/LICENSE.txt")) {
        Copy-Item "$dep/LICENSE.txt" "$legal/CEF.txt" -Force
      }
    }
    Copy-Item "$Src/plugins/obs-browser/COPYING" "$legal/obs-browser.txt" -Force
    if (!$env:GITHUB_ACTIONS) {python "$Root/tools/voice.py" "$Root/dist/data/tchurch/speech"}
  }
} finally {Pop-Location}
