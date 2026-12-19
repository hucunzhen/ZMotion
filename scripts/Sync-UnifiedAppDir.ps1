#requires -Version 5.1
<#
.SYNOPSIS
  仅同步 native DLL / 配置 / 样例到统一运行目录 dist\app。
  不覆盖托管 exe / runtimeconfig（那些必须来自自包含 publish，否则会弹「缺少 .NET」）。
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path $PSScriptRoot -Parent
. (Join-Path $RepoRoot "scripts\Get-ZMotionPaths.ps1")

$AppDir = $script:ZMotionAppDir
$PfRoot = $script:ZMotionPfRoot
$MfRoot = $script:ZMotionMfRoot
$PfNative = Join-Path $PfRoot "native"

New-Item -ItemType Directory -Force -Path $AppDir | Out-Null

function Copy-IfExists([string]$Src, [string]$DestName = $null) {
    if (-not (Test-Path $Src)) { return $false }
    $name = if ($DestName) { $DestName } else { Split-Path $Src -Leaf }
    Copy-Item $Src (Join-Path $AppDir $name) -Force
    Write-Host "  + $name" -ForegroundColor DarkGray
    return $true
}

Write-Host "==> Sync (native/config only) -> $AppDir" -ForegroundColor Cyan

# Native PF
Copy-IfExists (Join-Path $PfNative "PlatformConfig\x64\$Configuration\PlatformConfig.dll") | Out-Null
Copy-IfExists (Join-Path $PfNative "PlatformMonitorClient\x64\$Configuration\PlatformMonitorClient.dll") | Out-Null
Copy-IfExists (Join-Path $PfNative "PlatformMonitorHost\x64\$Configuration\PlatformMonitor.exe") | Out-Null

# Native MotionFlow
Copy-IfExists (Join-Path $MfRoot "native\MotionOperatorNative\x64\$Configuration\MotionOperatorNative.dll") | Out-Null

# Zaux runtime
$zaux = Join-Path $MfRoot "native\third_party\zmotion"
foreach ($zm in @("zauxdll.dll", "zmotion.dll")) {
    Copy-IfExists (Join-Path $zaux $zm) | Out-Null
}
$bundle = Join-Path $PfRoot "scripts\bundle-zmotion-dlls.ps1"
if (Test-Path $bundle) {
    & $bundle -DestDir $AppDir
}

# Config (seed, do not overwrite existing user appsettings in dist\app)
$configSrc = Join-Path $PfRoot "config\appsettings.json"
$configDest = Join-Path $AppDir "config"
New-Item -ItemType Directory -Force -Path $configDest | Out-Null
. (Join-Path $RepoRoot "scripts\Sync-UserConfig.ps1")
Sync-UserConfigFiles -SourceAppsettings $configSrc -DestConfigDir $configDest

# Samples
$samples = Join-Path $MfRoot "samples"
if (Test-Path $samples) {
    $samplesDest = Join-Path $AppDir "samples"
    if (Test-Path $samplesDest) { Remove-Item $samplesDest -Recurse -Force }
    Copy-Item $samples $samplesDest -Recurse -Force
    Write-Host "  + samples\" -ForegroundColor DarkGray
}

$ver = Get-ZMotionVersion
Set-Content -Path (Join-Path $AppDir "VERSION.txt") -Encoding UTF8 -Value @(
    "ZMotion unified app $ver"
    "Build: $(Get-Date -Format o)"
    "Configuration: $Configuration"
    "Layout: PlatformFoundation + MotionFlow -> same directory"
)

Write-Host "Unified app dir ready: $AppDir" -ForegroundColor Green
