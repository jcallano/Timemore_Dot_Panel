# Captura de la pantalla del panel por WiFi, sin cable: orden P de la consola del panel, que pasa por el
# coprocesador (puerto 2323). El panel manda la imagen comprimida (RLE) por el I2C; tarda unos segundos y
# mientras tanto el táctil va lento. El BLE sigue conectado: sirve para capturar estados reales.
#
#   powershell -ExecutionPolicy Bypass -File tools\captura.ps1                         docs\img\pantallas\captura_<fecha>.png
#   powershell -ExecutionPolicy Bypass -File tools\captura.ps1 -Nombre e06_shot        docs\img\pantallas\e06_shot.png
#   ... -OutDir C:\temp   ... -Dir 192.168.101.72 (sin mDNS)
#
# Formato (dot_panel.ino, fb_capture_remote): "FBRLE x y w h bytes suma\n", trozos [n][RGB565 LE] y "\nFBEND\n".
# Por el USB sigue estando tools\fbdump.ps1 (orden D, sin comprimir).
param(
  [string]$Dir = 'dotcopro.local',
  [string]$Nombre = '',
  [string]$OutDir = '',
  [int]$Seg = 90
)

$ErrorActionPreference = 'Stop'
$raiz = Split-Path -Parent $PSScriptRoot
if ($OutDir -eq '') { $OutDir = Join-Path $raiz 'docs\img\pantallas' }
if ($Nombre -eq '') { $Nombre = 'captura_' + (Get-Date -Format 'yyyyMMdd_HHmmss') }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$png = (Join-Path $OutDir ($Nombre -replace "\.png$", "")) + ".png"

Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @"
using System; using System.Drawing; using System.Drawing.Imaging; using System.Runtime.InteropServices;
public static class Rle565 {
  // Devuelve null si los datos no llenan justo w x h
  public static Bitmap Decode(byte[] src, int off, int len, int w, int h) {
    var px = new byte[w * h * 3];
    int o = 0, end = off + len, total = w * h * 3;
    for (int i = off; i + 3 <= end; i += 3) {
      int n = src[i]; int p = src[i + 1] | (src[i + 2] << 8);
      byte b = (byte)((p & 0x1F) << 3), g = (byte)(((p >> 5) & 0x3F) << 2), r = (byte)(((p >> 11) & 0x1F) << 3);
      for (int k = 0; k < n; k++) { if (o >= total) return null; px[o++] = b; px[o++] = g; px[o++] = r; }
    }
    if (o != total) return null;
    var bmp = new Bitmap(w, h, PixelFormat.Format24bppRgb);
    var bd = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format24bppRgb);
    for (int y = 0; y < h; y++) Marshal.Copy(px, y * w * 3, bd.Scan0 + y * bd.Stride, w * 3);
    bmp.UnlockBits(bd);
    return bmp;
  }
  public static uint Sum(byte[] src, int off, int len) { uint s = 0; for (int i = 0; i < len; i++) s += src[off + i]; return s; }
}
"@

$c = New-Object System.Net.Sockets.TcpClient
try { $c.Connect($Dir, 2323) } catch { throw "no conecto con ${Dir}:2323 (¿WiFi del coprocesador? usa -Dir <ip>)" }
$c.NoDelay = $true
$s = $c.GetStream()
$s.ReadTimeout = 1000
Start-Sleep -Milliseconds 800   # el panel tarda hasta 250 ms en enterarse de que hay un PC
while ($s.DataAvailable) { [void]$s.Read((New-Object byte[] 4096), 0, 4096) }
$cmd = [Text.Encoding]::ASCII.GetBytes("P`n")
$s.Write($cmd, 0, $cmd.Length)

$latin = [Text.Encoding]::GetEncoding(28591)   # 1 byte = 1 carácter
$ms = New-Object System.IO.MemoryStream
$buf = New-Object byte[] 65536
$t0 = Get-Date
$deadline = $t0.AddSeconds($Seg)
$hdrAt = -1; $dataAt = -1; $need = -1; $w = 0; $h = 0; $sum = [uint32]0
$lastPct = -1
while ((Get-Date) -lt $deadline) {
  if ($s.DataAvailable) { $n = $s.Read($buf, 0, $buf.Length); $ms.Write($buf, 0, $n) } else { Start-Sleep -Milliseconds 20 }
  if ($hdrAt -lt 0) {
    $txt = $latin.GetString($ms.ToArray())
    $hdrAt = $txt.IndexOf('FBRLE ')
    if ($hdrAt -ge 0) {
      $nl = $txt.IndexOf("`n", $hdrAt)
      if ($nl -lt 0) { $hdrAt = -1; continue }
      $f = $txt.Substring($hdrAt + 6, $nl - $hdrAt - 6).Trim().Split(' ')
      $w = [int]$f[2]; $h = [int]$f[3]; $need = [int]$f[4]; $sum = [uint32]$f[5]
      $dataAt = $nl + 1
      Write-Output ("panel: {0}x{1}, {2:N0} KB comprimida" -f $w, $h, ($need / 1024))
    } elseif ($txt.Contains('[CAP]')) { Write-Output $txt.Trim(); break }
  }
  if ($dataAt -ge 0) {
    $got = $ms.Length - $dataAt
    $pct = [int](100 * [Math]::Min($got, $need) / $need)
    if ($pct / 25 -ne $lastPct / 25 -and $pct % 25 -eq 0) { Write-Output "  $pct %"; $lastPct = $pct }
    if ($got -ge $need + 6) { break }
  }
}
$c.Close()
$secs = ((Get-Date) - $t0).TotalSeconds
if ($dataAt -lt 0) { throw "el panel no mandó la captura (¿firmware sin orden P o coprocesador sin enlace?)" }
$data = $ms.ToArray()
if ($data.Length - $dataAt -lt $need) { throw ("captura incompleta: {0} de {1} bytes en {2:N0} s" -f ($data.Length - $dataAt), $need, $secs) }
$got = [Rle565]::Sum($data, $dataAt, $need)
if ($got -ne $sum) { throw "captura corrupta (suma $got, esperada $sum): se perdieron datos por el camino" }
$bmp = [Rle565]::Decode($data, $dataAt, $need, $w, $h)
if ($null -eq $bmp) { throw "captura corrupta: los datos no llenan ${w}x${h}" }
$bmp.Save($png, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output ("guardada {0} ({1:N1} s, {2:N1} KB/s)" -f $png, $secs, ($need / 1024 / $secs))
