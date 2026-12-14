#requires -Version 5.1
<#
.SYNOPSIS
  build-and-pack.bat：默认打 Inno 安装包；加 -PortableOnly 仅便携目录。
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$PortableOnly,

    [switch]$RebuildNative,

    [string]$Iscc = ""
)

$Root = Split-Path $PSScriptRoot -Parent
$ZMotionRoot = Split-Path $Root -Parent
. (Join-Path $ZMotionRoot "scripts\Build-FailTrap.ps1")

if ($PortableOnly) {
    & (Join-Path $PSScriptRoot "build-portable.ps1") -Configuration $Configuration -RebuildNative:$RebuildNative
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    exit 0
}

& (Join-Path $PSScriptRoot "build-installer.ps1") -Configuration $Configuration -Iscc $Iscc -RebuildNative:$RebuildNative
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }