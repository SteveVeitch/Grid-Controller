# Story 23 - stage the generated user manual into dist/ and refresh SHA256SUMS.txt.
#
# Usage (from the repo root, after a Windows or Android build has generated the HTML):
#   pwsh scripts/stage-manual.ps1 [-Version 1.0.1] [-Html build/ui/manual/GridController-User-Manual.html] [-Dist dist]
#
# The generated HTML is byte-deterministic (no timestamps): the versioned copy
# matches the release file naming (GridController-v<version>-User-Manual.html)
# and an unversioned copy gives a stable link.

param(
    [string]$Version = "1.0.1",
    [string]$Html = "build/ui/manual/GridController-User-Manual.html",
    [string]$Dist = "dist"
)

$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$htmlPath = Join-Path $root $Html
$distDir = Join-Path $root $Dist

if (-not (Test-Path $htmlPath)) {
    Write-Error "manual HTML not found: $htmlPath (build the project first so the generator runs)"
    exit 1
}
New-Item -ItemType Directory -Path $distDir -Force | Out-Null

$versioned = Join-Path $distDir "GridController-v$Version-User-Manual.html"
$stable = Join-Path $distDir "GridController-User-Manual.html"
Copy-Item $htmlPath $versioned -Force
Copy-Item $htmlPath $stable -Force
Write-Host "[stage-manual] staged $versioned"
Write-Host "[stage-manual] staged $stable"

$sums = Join-Path $distDir "SHA256SUMS.txt"
$lines = Get-ChildItem $distDir -File |
    Where-Object { $_.Name -ne "SHA256SUMS.txt" } |
    Sort-Object Name |
    ForEach-Object {
        $hash = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $($_.Name)"
    }
Set-Content -Path $sums -Value $lines -Encoding ascii
Write-Host "[stage-manual] wrote $sums ($($lines.Count) files)"
