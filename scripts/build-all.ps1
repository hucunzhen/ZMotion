#requires -Version 5.1
<#
.SYNOPSIS
  ZMotion 工作区一键：PlatformFoundation + MotionFlow 原生编译与 Inno 安装包。

.EXAMPLE
  .\build-all.bat
  .\build-all.bat release
  powershell -File scripts\build-all.ps1 -PortableOnly
  powershell -File scripts\build-all.ps1 -SkipMotionFlow
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$PortableOnly,

    [switch]$SkipPlatformFoundation,

    [switch]$SkipMotionFlow,

    [switch]$RebuildNative,

    [string]$Iscc = ""
)

$RepoRoot = Split-Path $PSScriptRoot -Parent
. (Join-Path $RepoRoot "scripts\Build-FailTrap.ps1")
$PfRoot = Join-Path $RepoRoot "PlatformFoundation"
$MfRoot = Join-Path $RepoRoot "MotionFlow"

function Write-Banner($msg) {
    Write-Host ""
    Write-Host "========================================" -ForegroundColor Green
    Write-Host " $msg" -ForegroundColor Green
    Write-Host "========================================" -ForegroundColor Green
}

function Assert-RepoLayout {
    if (-not (Test-Path (Join-Path $PfRoot "build-and-pack.bat"))) {
        throw "未找到 PlatformFoundation：$PfRoot"
    }
    if (-not (Test-Path (Join-Path $MfRoot "build-installer.bat"))) {
        throw "未找到 MotionFlow：$MfRoot"
    }
}

Assert-RepoLayout
Write-Banner "ZMotion 全量构建  Configuration=$Configuration  Repo=$RepoRoot"
$sw = [System.Diagnostics.Stopwatch]::StartNew()

if (-not $SkipPlatformFoundation) {
    Write-Banner "1/2 PlatformFoundation"
    $pfArgs = @{ Configuration = $Configuration; RebuildNative = $RebuildNative }
    if ($Iscc) { $pfArgs.Iscc = $Iscc }
    if ($PortableOnly) {
        & (Join-Path $PfRoot "scripts\build-portable.ps1") -Configuration $Configuration -RebuildNative:$RebuildNative
    } else {
        & (Join-Path $PfRoot "scripts\build-installer.ps1") @pfArgs
    }
    if ($LASTEXITCODE -ne 0) { throw "PlatformFoundation 构建失败 (exit $LASTEXITCODE)" }
} else {
    Write-Host "跳过 PlatformFoundation (-SkipPlatformFoundation)" -ForegroundColor Yellow
}

if (-not $SkipMotionFlow) {
    if ($PortableOnly) {
        Write-Host "提示: -PortableOnly 仅影响 PlatformFoundation；MotionFlow 仍打完整安装包。" -ForegroundColor Yellow
    }
    Write-Banner "2/2 MotionFlow"
    $mfScript = Join-Path $MfRoot "scripts\build-installer.ps1"
    $mfArgs = @{ Configuration = $Configuration; RebuildNative = $RebuildNative }
    if ($Iscc) { $mfArgs.Iscc = $Iscc }
    & $mfScript @mfArgs
    if ($LASTEXITCODE -ne 0) { throw "MotionFlow 构建失败 (exit $LASTEXITCODE)" }
} else {
    Write-Host "跳过 MotionFlow (-SkipMotionFlow)" -ForegroundColor Yellow
}

$sw.Stop()
Write-Host ""
Write-Host "全量完成，用时 $([int]$sw.Elapsed.TotalMinutes)m $($sw.Elapsed.Seconds)s" -ForegroundColor Green
Write-Host "  PlatformFoundation 发布: $(Join-Path $PfRoot 'dist\installer-publish')"
Write-Host "  PlatformFoundation 安装包: $(Join-Path $PfRoot 'dist\setup')"
Write-Host "  MotionFlow 发布:         $(Join-Path $MfRoot 'dist\installer-publish')"
Write-Host "  MotionFlow 安装包:       $(Join-Path $MfRoot 'dist\setup')"