<#
.SYNOPSIS
  Phase 17 M3a: builds the pose preview of the dance library and the browser viewer.

.DESCRIPTION
  Builds the Release unit tests (and runs them), runs `unit_tests.exe --dance-preview` into
  build\dance-preview\preview.json (format 2: every phrase clip) and build\dance-preview\preview-engine-<n>.json (one file per engine run: the engine clips at 30 fps with their beat times - one per dance style and the 110 s Auto walk) and the list preview-engines.json (each file must stay below 16,000,000 bytes) and copies docs\dance\preview\index.html and the shipped model (as model.glb)
  next to it. Serve that folder over http to view it (the page loads model.glb, preview.json, preview-engines.json and the files it lists by relative
  path); it can also be published as an artifact.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\dance-preview.ps1
#>
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root 'build\dance-preview'

& (Join-Path $root 'build.ps1') -Test
if ($LASTEXITCODE -ne 0) { throw "build or unit tests failed ($LASTEXITCODE)" }

New-Item -ItemType Directory -Force $out | Out-Null
# engine files of an earlier export (a stale preview-engine.json or a higher-numbered preview-engine-<n>.json) would be
# published with the new ones
Get-ChildItem $out -Filter 'preview-engine*.json' | Remove-Item -Force
$exe = Join-Path $root 'build\tests\Release\unit_tests.exe'
& $exe --dance-preview (Join-Path $out 'preview.json')
if ($LASTEXITCODE -ne 0) { throw "dance-preview export failed ($LASTEXITCODE)" }

Copy-Item (Join-Path $root 'docs\dance\preview\index.html') (Join-Path $out 'index.html') -Force
Copy-Item (Join-Path $root 'content\models\skeleton\skeleton-30k-slim.glb') (Join-Path $out 'model.glb') -Force

# SURI (spike): the music runs (tools\dance-lab\music\samples): the engine on each recording, appended to the run list, and
# the mp3s the viewer plays with Beat = Music. Needs Python (numpy) and ffmpeg; without them the preview has no music runs.
$py = Get-Command python -ErrorAction SilentlyContinue
if ($py) {
    & $py.Source (Join-Path $root 'tools\dance-lab\music\prepare.py') $root $out
    if ($LASTEXITCODE -ne 0) { Write-Warning "music runs failed ($LASTEXITCODE); the preview has no music runs" }
} else { Write-Warning 'python not found; the preview has no music runs' }

Get-ChildItem $out | ForEach-Object { '{0,-14} {1,12:N0} bytes' -f $_.Name, $_.Length }
