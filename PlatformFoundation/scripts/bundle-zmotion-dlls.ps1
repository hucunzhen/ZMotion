#requires -Version 5.1
<#
.SYNOPSIS
  将正运动 x64 运行时 DLL 复制到 publish / 便携目录。

  优先级：$PlatformZMotionSdk64DllDir（installer\inno.config.ps1）>
           已解压目录参数 > 从 $PlatformZMotionSdkZip 内 64DLL 条目提取。
#>
param(
    [Parameter(Mandatory)]
    [string]$DestDir
)

$ErrorActionPreference = "Stop"
$Root = Split-Path $PSScriptRoot -Parent
$innoConfig = Join-Path $Root "installer\inno.config.ps1"
if (Test-Path $innoConfig) { . $innoConfig }

$dllNames = @("zauxdll.dll", "zmotion.dll")
$searchDirs = @()

if ($env:PLATFORM_ZMOTION_SDK_64DLL -and (Test-Path -LiteralPath $env:PLATFORM_ZMOTION_SDK_64DLL)) {
    $searchDirs += $env:PLATFORM_ZMOTION_SDK_64DLL
}
if ((Get-Variable -Name PlatformZMotionSdk64DllDir -ErrorAction SilentlyContinue) -and
    $PlatformZMotionSdk64DllDir -and (Test-Path -LiteralPath $PlatformZMotionSdk64DllDir)) {
    $searchDirs += $PlatformZMotionSdk64DllDir
}

# 用户常用的解压路径（zip 同名文件夹或 RTSys 旁）
$fallbackDirs = @(
    "D:\work\ZMotion开发资料\SDK\Windows_C++_64位\Windows C++（64位）\64DLL",
    "D:\work\ZMotion开发资料\SDK\Windows C++（64位）\64DLL"
)
foreach ($d in $fallbackDirs) {
    if (Test-Path -LiteralPath $d) { $searchDirs += $d }
}

$zipPath = $null
if ($env:PLATFORM_ZMOTION_SDK_ZIP -and (Test-Path -LiteralPath $env:PLATFORM_ZMOTION_SDK_ZIP)) {
    $zipPath = $env:PLATFORM_ZMOTION_SDK_ZIP
} elseif ((Get-Variable -Name PlatformZMotionSdkZip -ErrorAction SilentlyContinue) -and
    $PlatformZMotionSdkZip -and (Test-Path -LiteralPath $PlatformZMotionSdkZip)) {
    $zipPath = $PlatformZMotionSdkZip
} else {
    $defaultZip = "D:\work\ZMotion开发资料\SDK\Windows_C++_64位.zip"
    if (Test-Path -LiteralPath $defaultZip) { $zipPath = $defaultZip }
}

New-Item -ItemType Directory -Force -Path $DestDir | Out-Null

function Copy-FromDir {
    param([string]$Dir)
    $ok = $true
    foreach ($name in $dllNames) {
        $src = Join-Path $Dir $name
        if (-not (Test-Path -LiteralPath $src)) { $ok = $false; continue }
        Copy-Item -LiteralPath $src (Join-Path $DestDir $name) -Force
        Write-Host "  Bundled $name from $Dir"
    }
    return $ok
}

foreach ($d in ($searchDirs | Select-Object -Unique)) {
    if (Copy-FromDir -Dir $d) { return }
}

if (-not $zipPath) {
    throw @"
未找到 ZMotion x64 DLL。请任选其一：
  1) 设置 installer\inno.config.ps1 中 `$PlatformZMotionSdkZip` 或 `$PlatformZMotionSdk64DllDir`
  2) 解压 SDK 到 ...\Windows C++（64位）\64DLL
  3) 环境变量 PLATFORM_ZMOTION_SDK_ZIP / PLATFORM_ZMOTION_SDK_64DLL
默认 zip：D:\work\ZMotion开发资料\SDK\Windows_C++_64位.zip
"@
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zipPrefix = "Windows C++（64位）/64DLL/"
$zip = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
try {
    foreach ($name in $dllNames) {
        $entryName = $zipPrefix + $name
        $entry = $zip.GetEntry($entryName)
        if (-not $entry) {
            throw "Zip entry missing in '$zipPath': $entryName"
        }
        $outFile = Join-Path $DestDir $name
        $stream = $entry.Open()
        try {
            $fs = [System.IO.File]::Create($outFile)
            try { $stream.CopyTo($fs) } finally { $fs.Dispose() }
        } finally { $stream.Dispose() }
        Write-Host "  Bundled $name from zip ($($entry.Length) bytes)"
    }
} finally {
    $zip.Dispose()
}