# SPDX-License-Identifier: GPL-2.0-or-later
# Runs only on a disposable Windows machine with a new application profile.
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
  throw 'Usa un equipo efímero de GitHub para esta comprobación.'
}
$root = (Resolve-Path "$PSScriptRoot/..").Path
$profileDir = "$env:APPDATA\Tchurch Studio Broadcast\obs-studio"
if (Test-Path $profileDir) {throw 'La prueba necesita un perfil vacío.'}
$install = "$env:ProgramFiles\Tchurch Studio"
if (Test-Path $install) {throw 'El instalador ya está presente.'}
$evidence = "$root\evidence"
New-Item -Path $evidence -ItemType Directory -Force | Out-Null
$env:TCHURCH_CI_TEST = "$env:RUNNER_TEMP\Studio test"
python "$PSScriptRoot/fixtures.py" "$env:TCHURCH_CI_TEST"
function Invoke-Setup([string]$binary) {
  $proc = Start-Process -FilePath $binary -ArgumentList '/S' -PassThru -Wait
  if ($proc.ExitCode -ne 0) {throw "El proceso terminó con código $($proc.ExitCode)"}
}
Invoke-Setup "$root\artifacts\Tchurch-Studio-Setup-x64.exe"
$bin = "$install\bin\64bit"
$env:QT_LOGGING_RULES = '*.debug=false'
$plugin = "$install\obs-plugins\64bit\studio-validation.dll"
$test = $env:TCHURCH_CI_TEST
$camera = '{37D8A790-39EA-4AB6-8BA0-F2F15F76E7F2}'
$proc = $null
try {
  foreach ($file in @("$bin\TchurchStudio.exe","$bin\PrepararMedio.exe","$install\Desinstalar.exe",
                      "$env:PUBLIC\Desktop\Tchurch Studio Transmisión.lnk",
                      "$env:ProgramData\Microsoft\Windows\Start Menu\Programs\Tchurch Studio Transmisión.lnk",
                      "HKLM:\Software\Classes\CLSID\$camera","HKLM:\Software\Classes\WOW6432Node\CLSID\$camera")) {
    if (!(Test-Path $file)) {throw "Falta $file"}
  }
  Write-Host 'PASS Instalación y cámara virtual de 32 y 64 bits'
  & "$install\data\tchurch\speech\Escucha.exe" --check
  Write-Host "PASS Reconocedor de voz local y modelo de español cargados"
  $cmd = Get-ChildItem "$root\.engine\build_x64" -Filter 'studio-commands.exe' -File -Recurse | Select-Object -First 1
  if (!$cmd) {throw 'No se encontró la prueba de órdenes'}
  Copy-Item $cmd.FullName "$bin\studio-commands.exe"
  try { & "$bin\studio-commands.exe" } finally { Remove-Item "$bin\studio-commands.exe" -Force }
  function Invoke-Worker([string]$inputFile,[string]$name,[string]$kind,[string]$expected,[int]$page=1) {
    $metadata = & "$bin\PrepararMedio.exe" "$test\$inputFile" "$test\$name.png" $kind $page
    Write-Host "Detalles $inputFile $metadata"
    $json = $metadata | ConvertFrom-Json
    if ($kind -eq 'pdf') {
      if ($json.paginas -ne 2 -or $json.pagina -ne $page) {throw 'Navegación de PDF incompleta'}
    } elseif ($json.tipo -ne $expected) {throw "Clasificación incorrecta para $inputFile"}
    if ($expected -ne 'audio' -and !(Test-Path "$test\$name.png")) {throw 'Falta la miniatura'}
    Write-Host "PASS $inputFile $expected"
  }
  Invoke-Worker 'foto.png' 'mini' 'imagen' 'imagen'
  Invoke-Worker 'audio.wav' 'onda' 'av' 'audio'
  Invoke-Worker 'paginas.pdf' 'segunda' 'pdf' 'diapositiva' 2
  $PSNativeCommandUseErrorActionPreference = $false
  & "$bin\PrepararMedio.exe" "$test\invalido.mp4" "$test\invalid.png" av | Out-Null
  if ($LASTEXITCODE -ne 1 -or (Test-Path "$test\invalid.png")) {throw 'Se aceptó un archivo no válido.'}
  $PSNativeCommandUseErrorActionPreference = $true
  Write-Host 'PASS Rechazo de archivos dañados'
  $module = Get-ChildItem "$root\.engine\build_x64" -Filter 'studio-validation.dll' -File -Recurse | Select-Object -First 1
  if (!$module) {throw 'Sin módulo de verificación'}
  Copy-Item $module.FullName $plugin
  $proc = Start-Process -FilePath "$bin\TchurchStudio.exe" -WorkingDirectory $bin -ArgumentList '--disable-shutdown-check','--verbose' -PassThru
  if (!$proc.WaitForExit(100000)) {
    $proc.Refresh()
    Write-Host "Ventana activa del estudio $($proc.MainWindowTitle)"
    throw 'La aplicación no completó el ensayo.'
  }
  if ($proc.ExitCode -ne 0) {throw "La aplicación terminó con código $($proc.ExitCode)"}
  $checks = Get-Content "$test\checks.txt" -Raw
  if (!$checks.Contains('PASS Estudio operativo') -or $checks.Contains('FAIL ') -or !(Test-Path "$test\inicio.png")) {
    throw 'La comprobación del estudio no terminó.'
  }
  Invoke-Worker 'ensayo.mkv' 'video' 'av' 'video'
  & "$bin\PrepararMedio.exe" "$test\ensayo.mkv" "$test\clip.mkv" clip 0 2300
  Invoke-Worker 'clip.mkv' 'recorte' 'av' 'video'
  & "$bin\PrepararMedio.exe" "$test\ensayo.mkv" "$test\frame.png" frame 200
  & "$bin\PrepararMedio.exe" "$test\ensayo.mkv" "$test\vertical.mp4" encode 0 1900 50
  $check = & "$bin\PrepararMedio.exe" "$test\vertical.mp4" "$test\vertical.png" av | ConvertFrom-Json
  if ($check.w -ne 720 -or $check.h -ne 1280) {throw "Exportación vertical incorrecta"}
  Write-Host "PASS Clip MP4 9:16"
  Add-Type -AssemblyName System.Drawing
  $bitmap = [System.Drawing.Bitmap]::new("$test\video.png")
  try {
    $color = $bitmap.GetPixel([int]($bitmap.Width/2),[int]($bitmap.Height*0.28))
    Write-Host "Muestra de color del ensayo $color"
    if ($color.B -lt 125 -or $color.B -lt $color.R+35) {throw 'El video no contiene la señal de prueba.'}
  } finally {$bitmap.Dispose()}
  Write-Host 'PASS Imagen real en la grabación y exportación del corte'
} finally {
  if ($proc -and !$proc.HasExited) {Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue}
  Remove-Item $plugin -Force -ErrorAction SilentlyContinue
  foreach ($name in 'inicio.png','studio.png','foto-estudio.png','video.png','segunda.png','checks.txt','productor.png','audio.png','chat.png','musica.png','vertical.png') {
    if (Test-Path "$test\$name") { Copy-Item "$test\$name" $evidence }
  }
  if (Test-Path "$test\checks.txt") { Get-Content "$test\checks.txt" }
  if (Test-Path "$profileDir\logs") {
    $log = Get-ChildItem "$profileDir\logs" | Sort-Object LastWriteTime | Select-Object -Last 1
    if ($log) { Get-Content $log.FullName | Where-Object {$_ -match 'error|failed|graphics|adapter|recording|[Dd]3[Dd]11|studio-validation|crash|render|obs-browser|encoder|virtualcam'} | Select-Object -Last 65 }
  }
}
$manifest = "$env:LOCALAPPDATA\Tchurch Studio Broadcast\Musica\playlist.json"
$before = (Get-FileHash $manifest).Hash
Invoke-Setup "$root\artifacts\Tchurch-Studio-Setup-x64.exe"
if ($before -ne (Get-FileHash $manifest).Hash) {throw 'La actualización cambió la biblioteca local.'}
Invoke-Setup "$install\Desinstalar.exe"
if ((Test-Path "$bin\TchurchStudio.exe") -or !(Test-Path $manifest) -or (Test-Path "HKLM:\Software\Classes\CLSID\$camera")) {
  throw 'No se pudo comprobar la desinstalación.'
}
Write-Host 'PASS Reinstalación y desinstalación sin eliminar datos locales'
