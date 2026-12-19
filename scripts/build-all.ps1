#requires -Version 5.1
<#
.SYNOPSIS
  ZMotion 全量：PlatformFoundation + MotionFlow → 同一 dist\app，同一安装包 {pf}\ZMotion。

.EXAMPLE
  .\build-all.bat
  powershell -File scripts\build-all.ps1 -DevOnly
  powershell -File scripts\build-all.ps1 -SkipInstaller
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$RebuildNative,

    [switch]$DevOnly,

    [switch]$SkipInstaller,

    [string]$Iscc = "",

    # 兼容旧参数（已忽略：不再分体打包）
    [switch]$PortableOnly,
    [switch]$SkipPlatformFoundation,
    [switch]$SkipMotionFlow
)

$RepoRoot = Split-Path $PSScriptRoot -Parent
. (Join-Path $RepoRoot "scripts\Build-FailTrap.ps1")

if ($PortableOnly) {
    Write-Warning "-PortableOnly 已弃用：请使用 -DevOnly（输出到 dist\app，不打安装包）"
    $DevOnly = $true
}
if ($SkipPlatformFoundation -or $SkipMotionFlow) {
    Write-Warning "-SkipPlatformFoundation / -SkipMotionFlow 已弃用：统一包必须两边一起编。"
}

$argsHash = @{
    Configuration = $Configuration
    RebuildNative = $RebuildNative
    DevOnly       = $DevOnly
    SkipInstaller = $SkipInstaller
}
if ($Iscc) { $argsHash.Iscc = $Iscc }

& (Join-Path $RepoRoot "scripts\build-unified-installer.ps1") @argsHash
exit $LASTEXITCODE
