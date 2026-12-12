# Copia el núcleo común (Timemore_Dot_Core) en los dos firmwares del panel:
#   firmware/dot_panel/src/core   (la placa de 7")
#   firmware/copro/src/core       (el coprocesador)
#
#   powershell -ExecutionPolicy Bypass -File tools\sync_core.ps1                 copia y anota la versión
#   powershell -ExecutionPolicy Bypass -File tools\sync_core.ps1 -Check          solo dice qué cambiaría
#   powershell -ExecutionPolicy Bypass -File tools\sync_core.ps1 -Core <ruta>    otro repo del núcleo
#
# Mientras el núcleo no esté publicado, el panel lleva una copia (igual que el OLED).
# No edites las carpetas src/core a mano: los cambios van al repo del núcleo y se traen con este script.
param(
  [string]$Core = 'C:\Users\jcall\Timemore_Dot_Core',
  [switch]$Check
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$targets = @('firmware\dot_panel\src\core', 'firmware\copro\src\core')
$src  = Join-Path $Core 'src'
if (-not (Test-Path $src)) { throw "No encuentro el núcleo en $src" }

# Versión del núcleo: commit y si tiene cambios sin guardar (git escribe en stderr si aún no hay commits:
# en PowerShell 5.1 eso es un error, así que aquí no se detiene)
$ErrorActionPreference = 'Continue'
$commit = (git -C $Core rev-parse --short HEAD 2>$null) | Select-Object -First 1
if (-not $commit -or $LASTEXITCODE -ne 0) { $commit = 'sin commit' }
$dirty = (git -C $Core status --porcelain -- src 2>$null)
$ErrorActionPreference = 'Stop'
$version = if ($dirty) { "$commit + cambios sin guardar" } else { $commit }
Write-Output "Núcleo: $Core ($version)"

$files = Get-ChildItem $src -File | Where-Object { $_.Extension -in '.h', '.cpp' }
foreach ($rel in $targets) {
  $dst = Join-Path $repo $rel
  $changes = @()
  foreach ($f in $files) {
    $target = Join-Path $dst $f.Name
    if (-not (Test-Path $target)) { $changes += "nuevo     $($f.Name)"; continue }
    if ((Get-FileHash $f.FullName).Hash -ne (Get-FileHash $target).Hash) { $changes += "cambia    $($f.Name)" }
  }
  foreach ($t in Get-ChildItem $dst -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in '.h', '.cpp' }) {
    if (-not (Test-Path (Join-Path $src $t.Name))) { $changes += "sobra     $($t.Name) (no está en el núcleo)" }
  }

  Write-Output "$($rel.Replace('\', '/')):"
  if ($changes.Count -eq 0) { Write-Output '  la copia ya está al día.' } else { $changes | ForEach-Object { Write-Output "  $_" } }
  if ($Check) { continue }

  New-Item -ItemType Directory -Force $dst | Out-Null
  foreach ($f in $files) { Copy-Item $f.FullName (Join-Path $dst $f.Name) -Force }
  foreach ($t in Get-ChildItem $dst -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in '.h', '.cpp' }) {
    if (-not (Test-Path (Join-Path $src $t.Name))) { Remove-Item $t.FullName -Confirm:$false }
  }
@"
Copia de Timemore_Dot_Core (núcleo común del OLED y del panel). No editar aquí:
los cambios van al repo del núcleo y se traen con tools/sync_core.ps1.
Versión del núcleo: $version
"@ | Set-Content -Encoding utf8 (Join-Path $dst 'CORE_VERSION')
}
if (-not $Check) { Write-Output 'Copiado. Versión anotada en el CORE_VERSION de cada copia.' }

# Código común de los dos firmwares del panel que usa Arduino (no cabe en el núcleo): firmware/shared
# -> firmware/<sketch>/src/shared. Se edita en firmware/shared y se copia con este mismo script.
$shared = Join-Path $repo 'firmware\shared'
if (Test-Path $shared) {
  foreach ($sk in @('firmware\dot_panel', 'firmware\copro')) {
    $dst = Join-Path $repo "$sk\src\shared"
    $sf = Get-ChildItem $shared -File | Where-Object { $_.Extension -in '.h', '.cpp' }
    $chg = @($sf | Where-Object { -not (Test-Path (Join-Path $dst $_.Name)) -or
      (Get-FileHash $_.FullName).Hash -ne (Get-FileHash (Join-Path $dst $_.Name)).Hash } | ForEach-Object { $_.Name })
    Write-Output "$($sk.Replace('\', '/'))/src/shared: $(if ($chg.Count) { 'cambia ' + ($chg -join ', ') } else { 'al día' })"
    if ($Check) { continue }
    New-Item -ItemType Directory -Force $dst | Out-Null
    foreach ($f in $sf) { Copy-Item $f.FullName (Join-Path $dst $f.Name) -Force }
  }
}
