# Compila el firmware del coprocesador y lo sube por WiFi (ArduinoOTA, puerto 3232), sin cable.
#
#   powershell -ExecutionPolicy Bypass -File tools\subir_copro.ps1
#   powershell -ExecutionPolicy Bypass -File tools\subir_copro.ps1 -Dir 192.168.1.50      (sin mDNS)
#   powershell -ExecutionPolicy Bypass -File tools\subir_copro.ps1 -SinCompilar           (sube la última compilación)
#
# La clave de subida es la del coprocesador ('O<clave>' por su consola; por defecto "dotpanel"). Se puede pasar
# con -Clave o dejarla en la variable de entorno DOTPANEL_OTA_PASS.
param(
  [string]$Dir = 'dotcopro.local',
  [string]$Clave = $(if ($env:DOTPANEL_OTA_PASS) { $env:DOTPANEL_OTA_PASS } else { 'dotpanel' }),
  [switch]$SinCompilar
)

$ErrorActionPreference = 'Stop'
$repo   = Split-Path -Parent $PSScriptRoot
$sketch = Join-Path $repo 'firmware\copro'
$build  = Join-Path $sketch 'build'
$fqbn   = 'esp32:esp32:esp32s3:USBMode=hwcdc,CDCOnBoot=cdc,FlashSize=8M,PSRAM=opi,PartitionScheme=default_8MB'
$cli    = 'C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'

if (-not $SinCompilar) {
  Write-Output "Compilando $sketch ..."
  & $cli compile --fqbn $fqbn --output-dir $build $sketch
  if ($LASTEXITCODE -ne 0) { throw 'la compilación falló' }
}
$bin = Join-Path $build 'copro.ino.bin'
if (-not (Test-Path $bin)) { throw "no encuentro $bin" }

# El espota del core instalado
$espota = Get-ChildItem "$env:LOCALAPPDATA\Arduino15\packages\esp32\hardware\esp32\*\tools\espota.exe" |
          Sort-Object FullName -Descending | Select-Object -First 1
if (-not $espota) { throw 'no encuentro espota.exe en el core esp32' }

# Resolver el nombre una vez (espota no siempre resuelve .local)
$ip = $Dir
if ($Dir -notmatch '^\d+\.\d+\.\d+\.\d+$') {
  try { $ip = ([System.Net.Dns]::GetHostAddresses($Dir) | Where-Object { $_.AddressFamily -eq 'InterNetwork' } |
               Select-Object -First 1).IPAddressToString } catch { throw "no encuentro '$Dir' en la red: usa -Dir <ip>" }
}

$t0 = Get-Date
Write-Output ("Subiendo {0:N0} KB a {1} ({2}) ..." -f ((Get-Item $bin).Length / 1KB), $Dir, $ip)
& $espota.FullName -i $ip -p 3232 "--auth=$Clave" -f $bin -r
if ($LASTEXITCODE -ne 0) { throw 'la subida falló' }
Write-Output ("Hecho en {0:N1} s. El coprocesador se reinicia." -f ((Get-Date) - $t0).TotalSeconds)
