#requires -Version 5.1
<#
.SYNOPSIS
  兼容入口：转发到仓库根 scripts\build-unified-installer.ps1（PF+MF 同一目录 / 同一安装包）。
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$SkipNative,

    [switch]$RebuildNative,

    [string]$Iscc = ""
)

$MfRoot = Split-Path $PSScriptRoot -Parent
$RepoRoot = Split-Path $MfRoot -Parent
Write-Host "MotionFlow build-installer → ZMotion unified installer (same dir as PlatformFoundation)" -ForegroundColor Cyan
if ($SkipNative) {
    Write-Warning "-SkipNative：仍会编译缺失的 native；统一包需要完整产物。"
}
$argsHash = @{ Configuration = $Configuration; RebuildNative = $RebuildNative }
if ($Iscc) { $argsHash.Iscc = $Iscc }
& (Join-Path $RepoRoot "scripts\build-unified-installer.ps1") @argsHash
exit $LASTEXITCODE
