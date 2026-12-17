# Compila el firmware del panel (7B) y lo sube por WiFi, sin cable.
#
#   powershell -ExecutionPolicy Bypass -File tools\subir_panel.ps1
#   powershell -ExecutionPolicy Bypass -File tools\subir_panel.ps1 -SinCompilar     (sube la última compilación)
#   powershell -ExecutionPolicy Bypass -File tools\subir_panel.ps1 -YaEnModo        (el panel ya está esperando)
#
# El panel no lleva WiFi y BLE a la vez. Este script le manda la orden 'U' por su consola (a través del
# coprocesador, puerto 2323): el panel se reinicia en el modo de actualización por WiFi (sin BLE, pantalla
# ACTUALIZAR PANEL), aparece como dotpanel.local y recibe el firmware con ArduinoOTA (puerto 3232). Al
# terminar se reinicia normal. Si la subida se corta, sigue el firmware anterior. Sin subida en 5 minutos,
# vuelve solo al modo normal.
#
# Una sola vez antes: la WiFi del panel, con 'N<red>|<clave>' por su consola (tools\consola.ps1 -Panel).
# La clave de subida es "dotpanel" (o -Clave, o la variable de entorno DOTPANEL_OTA_PASS).
param(
  [string]$Copro = 'dotcopro.local',
  [string]$Dir = 'dotpanel.local',
  [string]$Clave = $(if ($env:DOTPANEL_OTA_PASS) { $env:DOTPANEL_OTA_PASS } else { 'dotpanel' }),
  [switch]$SinCompilar,
  [switch]$YaEnModo
)

$ErrorActionPreference = 'Stop'
$repo   = Split-Path -Parent $PSScriptRoot
$sketch = Join-Path $repo 'firmware\dot_panel'
$build  = Join-Path $sketch 'build'
$fqbn   = 'esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=default,UploadSpeed=230400'
$cli    = 'C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'

if (-not $SinCompilar) {
  Write-Output "Compilando $sketch ..."
  & $cli compile --fqbn $fqbn --output-dir $build $sketch
  if ($LASTEXITCODE -ne 0) { throw 'la compilacion fallo' }
}
$bin = Join-Path $build 'dot_panel.ino.bin'
if (-not (Test-Path $bin)) { throw "no encuentro $bin" }

$espota = Get-ChildItem "$env:LOCALAPPDATA\Arduino15\packages\esp32\hardware\esp32\*\tools\espota.exe" |
          Sort-Object FullName -Descending | Select-Object -First 1
if (-not $espota) { throw 'no encuentro espota.exe en el core esp32' }

function Resolve-Ipv4([string]$name) {
  if ($name -match '^\d+\.\d+\.\d+\.\d+$') { return $name }
  try {
    return ([System.Net.Dns]::GetHostAddresses($name) | Where-Object { $_.AddressFamily -eq 'InterNetwork' } |
            Select-Object -First 1).IPAddressToString
  } catch { return $null }
}

if (-not $YaEnModo) {
  Write-Output "Pidiendo al panel el modo actualizacion (orden 'U' via $Copro`:2323) ..."
  $c = New-Object System.Net.Sockets.TcpClient
  $c.Connect($Copro, 2323)
  $s = $c.GetStream()
  Start-Sleep -Milliseconds 600          # que el panel vea al cliente antes de la orden
  $b = [Text.Encoding]::ASCII.GetBytes("U`n")
  $s.Write($b, 0, $b.Length)
  $s.Flush()
  Start-Sleep -Seconds 2
  $c.Close()
}

# Esperar a que el panel aparezca en la red (arranque + WiFi: ~10-20 s)
$ip = $null
$t0 = Get-Date
while (-not $ip) {
  if (((Get-Date) - $t0).TotalSeconds -gt 60) { throw "el panel no aparece como '$Dir': usa -Dir <ip> o mira su pantalla" }
  Start-Sleep -Seconds 2
  $cand = Resolve-Ipv4 $Dir
  # ArduinoOTA va por UDP: basta con que responda al ping
  if ($cand -and (New-Object System.Net.NetworkInformation.Ping).Send($cand, 1000).Status -eq 'Success') { $ip = $cand }
}

$t0 = Get-Date
Write-Output ("Subiendo {0:N0} KB a {1} ({2}) ..." -f ((Get-Item $bin).Length / 1KB), $Dir, $ip)
& $espota.FullName -i $ip -p 3232 "--auth=$Clave" -f $bin -r
if ($LASTEXITCODE -ne 0) { throw 'la subida fallo (el panel sigue con el firmware anterior)' }
Write-Output ("Hecho en {0:N1} s. El panel se reinicia en modo normal." -f ((Get-Date) - $t0).TotalSeconds)
