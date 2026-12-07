# Copia el núcleo común (Timemore_Dot_Core) en firmware/dot_panel/src/core.
#
#   powershell -ExecutionPolicy Bypass -File tools\sync_core.ps1                 copia y anota la versión
#   powershell -ExecutionPolicy Bypass -File tools\sync_core.ps1 -Check          solo dice qué cambiaría
#   powershell -ExecutionPolicy Bypass -File tools\sync_core.ps1 -Core <ruta>    otro repo del núcleo
#
# Mientras el núcleo no esté publicado, el panel lleva una copia (igual que el OLED).
# No edites firmware/dot_panel/src/core a mano: los cambios van al repo del núcleo y se traen con este script.
param(
  [string]$Core = 'C:\Users\jcall\Timemore_Dot_Core',
  [switch]$Check
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$dst  = Join-Path $repo 'firmware\dot_panel\src\core'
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

$files = Get-ChildItem $src -File | Where-Object { $_.Extension -in '.h', '.cpp' }
$changes = @()
foreach ($f in $files) {
  $target = Join-Path $dst $f.Name
  if (-not (Test-Path $target)) { $changes += "nuevo     $($f.Name)"; continue }
  if ((Get-FileHash $f.FullName).Hash -ne (Get-FileHash $target).Hash) { $changes += "cambia    $($f.Name)" }
}
foreach ($t in Get-ChildItem $dst -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in '.h', '.cpp' }) {
  if (-not (Test-Path (Join-Path $src $t.Name))) { $changes += "sobra     $($t.Name) (no está en el núcleo)" }
}

Write-Output "Núcleo: $Core ($version)"
if ($changes.Count -eq 0) { Write-Output 'La copia ya está al día.' } else { $changes | ForEach-Object { Write-Output "  $_" } }
if ($Check) { return }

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
Write-Output "Copiado. Versión anotada en firmware/dot_panel/src/core/CORE_VERSION."
