# SPDX-License-Identifier: GPL-3.0-or-later
param(
    [ValidateSet('Release', 'Debug')][string]$Config = 'Release',
    [string]$Version = '1.0.0'
)
$ErrorActionPreference = 'Stop'

$repo = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$buildDir = Join-Path $repo "build\$Config"
$releasesDir = Join-Path $repo "releases"
$stageDir = Join-Path $repo "build\package-stage"
$zipPath = Join-Path $releasesDir "CondGuard-$Version.zip"

$requiredFiles = @(
    @{ Src = (Join-Path $buildDir "CondGuard.dll");           Dst = "SKSE\Plugins\CondGuard.dll" },
    @{ Src = (Join-Path $buildDir "CondGuard.pdb");           Dst = "SKSE\Plugins\CondGuard.pdb" },
    @{ Src = (Join-Path $repo "config\CondGuard.ini");        Dst = "SKSE\Plugins\CondGuard.ini" },
    @{ Src = (Join-Path $repo "LICENSE");                     Dst = "LICENSE" },
    @{ Src = (Join-Path $repo "README.md");                   Dst = "README.md" }
)

foreach ($f in $requiredFiles) {
    if (!(Test-Path -LiteralPath $f.Src)) {
        throw "[CondGuard] Missing required package input: $($f.Src)"
    }
}

if (Test-Path -LiteralPath $stageDir) {
    Remove-Item -LiteralPath $stageDir -Recurse -Force
}
New-Item -ItemType Directory -Path $stageDir -Force | Out-Null
New-Item -ItemType Directory -Path $releasesDir -Force | Out-Null

foreach ($f in $requiredFiles) {
    $destFull = Join-Path $stageDir $f.Dst
    $destParent = Split-Path -Parent $destFull
    if (!(Test-Path -LiteralPath $destParent)) {
        New-Item -ItemType Directory -Path $destParent -Force | Out-Null
    }
    Copy-Item -LiteralPath $f.Src -Destination $destFull -Force
}

if (Test-Path -LiteralPath $zipPath) {
    Remove-Item -LiteralPath $zipPath -Force
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($stageDir, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)

Remove-Item -LiteralPath $stageDir -Recurse -Force

Write-Host "[CondGuard] Packaged: $zipPath"
