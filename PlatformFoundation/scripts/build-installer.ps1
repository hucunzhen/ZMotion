#requires -Version 5.1
<#
.SYNOPSIS
  兼容入口：转发到仓库根 scripts\build-unified-installer.ps1（PF+MF 同一目录 / 同一安装包）。
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$RebuildNative,

    [string]$Iscc = ""
)

$PfRoot = Split-Path $PSScriptRoot -Parent
$RepoRoot = Split-Path $PfRoot -Parent
Write-Host "PlatformFoundation build-installer → ZMotion unified installer (includes MotionFlow Studio)" -ForegroundColor Cyan
$argsHash = @{ Configuration = $Configuration; RebuildNative = $RebuildNative }
if ($Iscc) { $argsHash.Iscc = $Iscc }
& (Join-Path $RepoRoot "scripts\build-unified-installer.ps1") @argsHash
exit $LASTEXITCODE
