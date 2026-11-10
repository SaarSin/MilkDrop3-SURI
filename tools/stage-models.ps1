<#
.SYNOPSIS
  Stages the allow-listed model files and MODELS-LICENSE.md into a models\ folder.

.DESCRIPTION
  The list is content\models\SHIPPED.txt (paths relative to content\models; blank lines and '#' lines
  are skipped). It is the one list for both the package (build.ps1 -Package / -StageOnly) and the dev
  build (the plugin.vcxproj post-build), so a local, untracked or unlicensed .glb in content\models is
  never copied. Any .glb under -Dest that is not on the list is deleted, because MilkDrop uses the first
  .glb in alphabetical order and a stale copy would win. A listed file that is missing is an error.

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\stage-models.ps1 -Dest build\Release\plugins\Milkdrop2\models
#>
param(
    [Parameter(Mandatory = $true)] [string]$Dest,
    [Parameter(DontShow)] [string]$Repo
)
$ErrorActionPreference = 'Stop'
if (-not $Repo) { $Repo = Split-Path -Parent $PSScriptRoot }
$modelsSrc = Join-Path $Repo 'content\models'
$listFile = Join-Path $modelsSrc 'SHIPPED.txt'
$licence = Join-Path $Repo 'content\MODELS-LICENSE.md'
if (-not (Test-Path -LiteralPath $listFile -PathType Leaf)) { throw "model list not found: $listFile" }
if (-not (Test-Path -LiteralPath $licence -PathType Leaf)) { throw "model licence not found: $licence" }

$shipped = @(Get-Content -LiteralPath $listFile -Encoding UTF8 |
    ForEach-Object { $_.Trim().Replace('/', '\') } | Where-Object { $_ -and -not $_.StartsWith('#') })
if ($shipped.Count -eq 0) { throw "model list is empty: $listFile" }
foreach ($rel in $shipped) {
    if ([IO.Path]::IsPathRooted($rel) -or ($rel.Split('\') -contains '..')) { throw "bad path in model list: $rel" }
    if (-not (Test-Path -LiteralPath (Join-Path $modelsSrc $rel) -PathType Leaf)) { throw "shipped model missing: $rel" }
}

New-Item -ItemType Directory -Force $Dest | Out-Null
$destFull = (Resolve-Path -LiteralPath $Dest).Path.TrimEnd('\')
$keep = @{}
foreach ($rel in $shipped) { $keep[$rel.ToLowerInvariant()] = $true }
foreach ($f in @(Get-ChildItem -LiteralPath $destFull -Recurse -File -Force -Filter '*.glb')) {
    $rel = $f.FullName.Substring($destFull.Length + 1)
    if (-not $keep.ContainsKey($rel.ToLowerInvariant())) {
        Remove-Item -LiteralPath $f.FullName -Force
        Write-Host "stage-models: removed unlisted model $rel"
    }
}
foreach ($rel in $shipped) {
    $dst = Join-Path $destFull $rel
    New-Item -ItemType Directory -Force (Split-Path -Parent $dst) | Out-Null
    Copy-Item -LiteralPath (Join-Path $modelsSrc $rel) -Destination $dst -Force
}
Copy-Item -LiteralPath $licence -Destination $destFull -Force
