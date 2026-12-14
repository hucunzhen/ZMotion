#requires -Version 5.1
<#
.SYNOPSIS
  自包含发布 + Inno Setup 安装包（版本来自根目录 VERSION）。

.EXAMPLE
  .\scripts\build-installer.ps1
  .\scripts\build-installer.ps1 -SkipNative -Iscc "C:\Program Files (x86)\Inno Setup 6\ISCC.exe"
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$SkipNative,

    [switch]$RebuildNative,

    [string]$Iscc = ""
)

$Root = Split-Path $PSScriptRoot -Parent
$ZMotionRoot = Split-Path $Root -Parent
. (Join-Path $ZMotionRoot "scripts\Build-FailTrap.ps1")
. (Join-Path $ZMotionRoot "scripts\Sync-UserConfig.ps1")
. (Join-Path $ZMotionRoot "scripts\Write-NativeArtifacts.ps1")
$WinRid = "win-x64"
$studioProj = Join-Path $Root "src\MotionFlow.Studio\MotionFlow.Studio.csproj"
$versionFile = Join-Path $Root "VERSION"
$nativeDllName = "MotionOperatorNative.dll"
$publishDir = Join-Path $Root "dist\installer-publish"
$setupOutDir = Join-Path $Root "dist\setup"
$issFile = Join-Path $Root "installer\MotionFlow.iss"
$samplesDir = Join-Path $Root "samples"
$innoConfig = Join-Path $Root "installer\inno.config.ps1"
if (Test-Path $innoConfig) {
    . $innoConfig
}

function Write-Step($msg) {
    Write-Host ""
    Write-Host "==> $msg" -ForegroundColor Cyan
}

function Find-ISCC {
    param([string]$Override)
    if ($Override -and (Test-Path $Override)) { return $Override }
    if ($env:MOTIONFLOW_ISCC -and (Test-Path $env:MOTIONFLOW_ISCC)) { return $env:MOTIONFLOW_ISCC }
    if ((Test-Path variable:MotionFlowIscc) -and (Test-Path $MotionFlowIscc)) {
        return $MotionFlowIscc
    }
    $names = @(
        "D:\Program Files\Inno Setup 7\ISCC.exe",
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "${env:ProgramFiles}\Inno Setup 6\ISCC.exe",
        "${env:ProgramFiles(x86)}\Inno Setup 7\ISCC.exe",
        "${env:ProgramFiles}\Inno Setup 7\ISCC.exe"
    )
    foreach ($p in $names) {
        if (Test-Path $p) { return $p }
    }
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

if (-not (Test-Path $versionFile)) {
    throw "Missing VERSION file at $versionFile"
}
$appVersion = (Get-Content $versionFile -Raw).Trim()
if ($appVersion -notmatch '^(\d+)\.(\d+)\.(\d+)$') {
    throw "VERSION must be x.y.z, got: $appVersion"
}
$versionFourPart = "$appVersion.0"

$isccPath = Find-ISCC -Override $Iscc
if (-not $isccPath) {
    throw @"
未找到 Inno Setup 编译器 ISCC.exe。
请安装 Inno Setup 6：https://jrsoftware.org/isdl.php
或编辑 installer\inno.config.ps1 / 环境变量 MOTIONFLOW_ISCC
"@
}

if (-not $SkipNative) {
    Write-Step "Build native ($Configuration)$(if ($RebuildNative) { ' [Rebuild]' })"
    & (Join-Path $Root "native\build-native.ps1") -Configuration $Configuration -StudioConfiguration $Configuration -Rebuild:$RebuildNative
    if ($LASTEXITCODE -ne 0) { throw "Native build failed." }
} else {
    Write-Host "Skipping native (-SkipNative)." -ForegroundColor Yellow
}

Write-Step "dotnet publish (self-contained, $WinRid)"
$userCfgBackup = Backup-UserConfigDir -Dir (Join-Path $publishDir "config")
if (Test-Path $publishDir) {
    Remove-Item -Recurse -Force $publishDir
}
New-Item -ItemType Directory -Force -Path $publishDir | Out-Null

$publishArgs = @(
    "publish", $studioProj,
    "-c", $Configuration,
    "-f", "net9.0-windows10.0.19041.0",
    "-o", $publishDir,
    "-r", $WinRid,
    "--self-contained", "true",
    "/p:PublishReadyToRun=true",
    "/p:IncludeNativeLibrariesForSelfExtract=true",
    "/p:SkipMotionNativeBuild=true"
)
& dotnet @publishArgs
if ($LASTEXITCODE -ne 0) { throw "dotnet publish failed." }

Write-Step "Bundle native DLL & extras"
$nativeRoot = Join-Path $Root "native"
$pfRoot = Join-Path $Root "..\PlatformFoundation\native"
$nativePrimary = Join-Path $Root "native\MotionOperatorNative\x64\$Configuration\$nativeDllName"
$nativeFallback = Join-Path $Root "src\MotionFlow.Studio\bin\$Configuration\net9.0-windows10.0.19041.0\$WinRid\$nativeDllName"
if (-not (Copy-NativeArtifact -Source $nativePrimary -DestinationFolder $publishDir -FallbackSource $nativeFallback -ArtifactName $nativeDllName)) {
    throw "Missing $nativeDllName — run native\build-native.ps1 (without -SkipNative)."
}
$zmotionDir = Join-Path $nativeRoot "third_party\zmotion"
foreach ($zm in @("zauxdll.dll", "zmotion.dll")) {
    $zsrc = Join-Path $zmotionDir $zm
    if (Test-Path $zsrc) { Copy-Item $zsrc (Join-Path $publishDir $zm) -Force }
}
foreach ($pf in @("PlatformConfig", "PlatformMonitorClient")) {
    $pfDll = Join-Path $pfRoot "$pf\x64\$Configuration\$pf.dll"
    if (Test-Path $pfDll) { Copy-Item $pfDll (Join-Path $publishDir "$pf.dll") -Force }
}
Write-NativeArtifactSummary -Paths @(
    (Join-Path $publishDir $nativeDllName)
    (Join-Path $publishDir "PlatformConfig.dll")
    (Join-Path $publishDir "PlatformMonitorClient.dll")
) -Heading "Bundled into installer-publish"
$cfgJson = Join-Path $Root "..\PlatformFoundation\config\appsettings.json"
if (Test-Path $cfgJson) {
    $cfgDir = Join-Path $publishDir "config"
    Write-Step "Bundle config example only (runtime: Platform Foundation appsettings)"
    Sync-UserConfigFiles -SourceAppsettings $cfgJson -DestConfigDir $cfgDir -ExampleOnly
    $readme = @"
MotionFlow Studio 不自带生效的 appsettings.json。
请安装 Platform Foundation / PlatformConfig Editor，或设置环境变量：
  ZMOTION_CONFIG_ROOT = （指向 config 目录，内含 appsettings.json）
安装 PF 时会自动写入该变量。配置编辑器保存的文件即 Studio / Native 读取的同一份。

本目录 appsettings.json.example 仅作字段参考，勿当作第二份现场配置。
"@
    Set-Content -Path (Join-Path $cfgDir "README.txt") -Encoding UTF8 -Value $readme
    Restore-UserConfigDir -Dir $cfgDir -Backup $userCfgBackup
    $bundled = Join-Path $cfgDir "appsettings.json"
    if (Test-Path $bundled) {
        Remove-Item $bundled -Force
        Write-Host "  removed bundled appsettings.json (unified PF config)" -ForegroundColor DarkGray
    }
} else {
    Write-Warning "PlatformFoundation config not found: $cfgJson"
}

$logViewerProj = Join-Path $Root "..\PlatformFoundation\src\PlatformFoundation.LogViewer\PlatformFoundation.LogViewer.csproj"
if (Test-Path $logViewerProj) {
    Write-Step "Publish PlatformFoundation.LogViewer"
    & dotnet publish $logViewerProj -c $Configuration -f net9.0-windows -r $WinRid `
        --self-contained true -o $publishDir /p:PublishReadyToRun=true
    if ($LASTEXITCODE -ne 0) { throw "LogViewer publish failed." }
}

if (Test-Path $samplesDir) {
    Copy-Item $samplesDir (Join-Path $publishDir "samples") -Recurse -Force
}
Set-Content -Path (Join-Path $publishDir "VERSION.txt") -Encoding UTF8 -Value @(
    "MotionFlow Studio $appVersion"
    "Build: $(Get-Date -Format o)"
    "Self-contained: yes"
    "RID: $WinRid"
)

Write-Step "Compile Inno Setup (v$appVersion)"
New-Item -ItemType Directory -Force -Path $setupOutDir | Out-Null

# Inno 需要反斜杠路径
$publishDirFull = (Resolve-Path $publishDir).Path
$setupOutFull = (Resolve-Path $setupOutDir).Path
$issFull = (Resolve-Path $issFile).Path

& $isccPath $issFull `
    "/DAppVersion=$appVersion" `
    "/DVersionFourPart=$versionFourPart" `
    "/DPublishDir=$publishDirFull" `
    "/DOutputDir=$setupOutFull"

if ($LASTEXITCODE -ne 0) { throw "ISCC failed (exit $LASTEXITCODE)" }

$setupExe = Join-Path $setupOutFull "MotionFlow-Setup-$appVersion.exe"
Write-Host ""
Write-Host "Done." -ForegroundColor Green
Write-Host "  Publish folder: $publishDirFull"
Write-Host "  Setup:          $setupExe"
if (Test-Path $setupExe) {
    $vi = (Get-Item $setupExe).VersionInfo
    Write-Host "  File version:   $($vi.FileVersion)"
    Write-Host "  Product:        $($vi.ProductVersion)"
}