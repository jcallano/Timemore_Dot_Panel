# Consola por WiFi (TCP): la del coprocesador (puerto 23) o, con -Panel, la del panel a través del coprocesador
# (puerto 2323). Lo mismo que sus puertos serie, sin cable.
#
#   powershell -ExecutionPolicy Bypass -File tools\consola.ps1                    interactiva (Ctrl+C para salir)
#   powershell -ExecutionPolicy Bypass -File tools\consola.ps1 -Orden s -Seg 2    manda una orden y escucha N s
#   powershell -ExecutionPolicy Bypass -File tools\consola.ps1 -Seg 30            solo escucha N s
#   ... -Dir 192.168.1.50                                                        sin mDNS
#   ... -Panel                                                                   la consola del panel (orden k, T, C...)
# La captura de pantalla del panel (D) solo sale por su USB.
#
# En modo interactivo cada línea que escribas se manda tal cual (con salto de línea): 's', 'k', 'V50'...
param(
  [string]$Dir = 'dotcopro.local',
  [int]$Puerto = 23,
  [switch]$Panel,
  [string]$Orden = '',
  [double]$Seg = 0
)

$ErrorActionPreference = 'Stop'
if ($Panel) { $Puerto = 2323 }
$c = New-Object System.Net.Sockets.TcpClient
try { $c.Connect($Dir, $Puerto) } catch { throw "no conecto con ${Dir}:$Puerto (¿WiFi del coprocesador? usa -Dir <ip>)" }
$c.NoDelay = $true
$s = $c.GetStream()
$enc = [System.Text.Encoding]::UTF8
$buf = New-Object byte[] 4096

function Read-Available {
  while ($s.DataAvailable) {
    $n = $s.Read($buf, 0, $buf.Length)
    if ($n -le 0) { return $false }
    [Console]::Out.Write($enc.GetString($buf, 0, $n))
  }
  return $c.Connected
}

if ($Orden -ne '' -or $Seg -gt 0) {
  Start-Sleep -Milliseconds 300
  [void](Read-Available)
  if ($Orden -ne '') { $b = $enc.GetBytes($Orden + "`n"); $s.Write($b, 0, $b.Length) }
  $fin = (Get-Date).AddSeconds([Math]::Max($Seg, 1))
  while ((Get-Date) -lt $fin) { if (-not (Read-Available)) { break }; Start-Sleep -Milliseconds 50 }
  $c.Close()
  return
}

Write-Output "Conectado a ${Dir}:$Puerto. Escribe órdenes ('s' estado, 'n' red...). Ctrl+C para salir."
$line = ''
try {
  while ($c.Connected) {
    if (-not (Read-Available)) { break }
    while ([Console]::KeyAvailable) {
      $k = [Console]::ReadKey($true)
      if ($k.Key -eq 'Enter') {
        [Console]::Out.WriteLine()
        $b = $enc.GetBytes($line + "`n"); $s.Write($b, 0, $b.Length); $line = ''
      } elseif ($k.Key -eq 'Backspace') {
        if ($line.Length) { $line = $line.Substring(0, $line.Length - 1); [Console]::Out.Write("`b `b") }
      } else {
        $line += $k.KeyChar; [Console]::Out.Write($k.KeyChar)
      }
    }
    Start-Sleep -Milliseconds 30
  }
} finally { $c.Close() }
