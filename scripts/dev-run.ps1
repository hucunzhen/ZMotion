#requires -Version 5.1
<#
.SYNOPSIS
  统一目录 dist\app：编译（可选）后杀掉旧进程并启动全部应用。

.EXAMPLE
  .\scripts\dev-run.ps1
  .\scripts\dev-run.ps1 -SkipBuild
  .\dev-run.bat
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$SkipBuild,

    [switch]$NoMonitor,
    [switch]$NoViewer,
    [switch]$NoConfigEditor,
    [switch]$NoStudio,

    [string]$FlowPath = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path $PSScriptRoot -Parent
. (Join-Path $RepoRoot "scripts\Get-ZMotionPaths.ps1")

$AppDir = $script:ZMotionAppDir
$Appsettings = Join-Path $AppDir "config\appsettings.json"
$PfConfigFallback = Join-Path $script:ZMotionPfRoot "config\appsettings.json"

function Write-Step([string]$msg) {
    Write-Host ""
    Write-Host "==> $msg" -ForegroundColor Cyan
}

function Stop-NamedProcesses([string[]]$Names) {
    foreach ($name in $Names) {
        Get-Process -Name $name -ErrorAction SilentlyContinue | ForEach-Object {
            Write-Host "  stop $($_.ProcessName) pid=$($_.Id)" -ForegroundColor Yellow
            Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
        }
    }
}

function Start-DevApp([string]$Title, [string]$Exe, [string[]]$ArgumentList = @(), [int]$WaitSec = 0) {
    if (-not $Exe -or -not (Test-Path $Exe)) {
        Write-Warning "跳过 $Title：找不到 $Exe"
        return $null
    }
    Write-Step "启动 $Title"
    Write-Host "  $Exe"
    $dir = Split-Path $Exe
    if ($ArgumentList.Count -gt 0) {
        return Start-Process -FilePath $Exe -ArgumentList $ArgumentList -WorkingDirectory $dir -PassThru
    }
    $p = Start-Process -FilePath $Exe -WorkingDirectory $dir -PassThru
    if ($WaitSec -gt 0) { Start-Sleep -Seconds $WaitSec }
    return $p
}

Write-Step "结束旧进程"
Stop-NamedProcesses @(
    "MotionFlow.Studio", "PlatformMonitor", "PlatformConfig.Editor",
    "PlatformMonitor.Viewer", "PlatformFoundation.LogViewer", "PlatformMotion.Operator"
)
Start-Sleep -Milliseconds 600

if (-not $SkipBuild) {
    Write-Step "统一自包含发布 -> dist\app（不依赖本机安装 .NET）"
    & (Join-Path $RepoRoot "scripts\build-unified-installer.ps1") -Configuration $Configuration -SkipInstaller
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} else {
    Write-Step "跳过完整发布；仅同步 native DLL 到已有 dist\app"
    if (-not (Test-Path (Join-Path $AppDir "MotionFlow.Studio.exe"))) {
        throw "dist\app 尚无自包含 Studio。请先不带 -SkipBuild 跑一次，或执行: build-all.bat release no-setup"
    }
    & (Join-Path $RepoRoot "scripts\Sync-UnifiedAppDir.ps1") -Configuration $Configuration
    # Sync 可能把框架依赖的 runtimeconfig 盖回去；若仍是 framework 依赖则警告
    $rc = Join-Path $AppDir "MotionFlow.Studio.runtimeconfig.json"
    if (Test-Path $rc) {
        $txt = Get-Content $rc -Raw
        if ($txt -match '"framework"' -and $txt -notmatch '"includedFrameworks"') {
            Write-Warning "MotionFlow.Studio 仍是框架依赖配置，可能弹「缺少 .NET」。请去掉 -SkipBuild 重新自包含发布。"
        }
    }
}

if (-not (Test-Path $AppDir)) {
    throw "缺少统一目录 $AppDir — 请先运行 build-all.bat / scripts\build-unified-installer.ps1 -DevOnly"
}

$env:PLATFORM_FOUNDATION_HOME = $AppDir
$env:ZMOTION_CONFIG_ROOT = if (Test-Path (Join-Path $AppDir "config")) {
    Join-Path $AppDir "config"
} else {
    Join-Path $script:ZMotionPfRoot "config"
}
if (Test-Path $Appsettings) {
    $env:MOTIONFLOW_APPSETTINGS = (Resolve-Path $Appsettings).Path
} elseif (Test-Path $PfConfigFallback) {
    $env:MOTIONFLOW_APPSETTINGS = (Resolve-Path $PfConfigFallback).Path
}
Write-Host "  APPDIR=$AppDir"
Write-Host "  ZMOTION_CONFIG_ROOT=$($env:ZMOTION_CONFIG_ROOT)"

$monitor = Join-Path $AppDir "PlatformMonitor.exe"
$viewer = Join-Path $AppDir "PlatformMonitor.Viewer.exe"
$editor = Join-Path $AppDir "PlatformConfig.Editor.exe"
$studio = Join-Path $AppDir "MotionFlow.Studio.exe"

if (-not $NoMonitor) {
    $monArgs = @()
    if (Test-Path $env:MOTIONFLOW_APPSETTINGS) { $monArgs += "--config", $env:MOTIONFLOW_APPSETTINGS }
    Start-DevApp "PlatformMonitor" $monitor $monArgs 2 | Out-Null
}
if (-not $NoViewer) { Start-DevApp "PlatformMonitor.Viewer" $viewer @() 1 | Out-Null }
if (-not $NoConfigEditor) { Start-DevApp "PlatformConfig.Editor" $editor | Out-Null }
if (-not $NoStudio) {
    $studioArgs = @()
    if ($FlowPath) {
        if (-not (Test-Path $FlowPath)) { throw "流程不存在: $FlowPath" }
        $studioArgs += (Resolve-Path $FlowPath).Path
    }
    Start-DevApp "MotionFlow.Studio" $studio $studioArgs | Out-Null
}

Start-Sleep -Seconds 2
Write-Step "检查进程"
$expect = @()
if (-not $NoMonitor) { $expect += "PlatformMonitor" }
if (-not $NoViewer) { $expect += "PlatformMonitor.Viewer" }
if (-not $NoConfigEditor) { $expect += "PlatformConfig.Editor" }
if (-not $NoStudio) { $expect += "MotionFlow.Studio" }
$failed = @()
foreach ($name in $expect) {
    $alive = @(Get-Process -Name $name -ErrorAction SilentlyContinue)
    if ($alive.Count -eq 0) {
        Write-Host "  FAIL $name" -ForegroundColor Red
        $failed += $name
    } else {
        Write-Host "  OK   $name pid=$($alive[0].Id)" -ForegroundColor Green
    }
}
if ($failed.Count -gt 0) {
    Write-Warning ("启动后退出: " + ($failed -join ", "))
}

Write-Host ""
Write-Host "统一运行目录: $AppDir" -ForegroundColor Green
