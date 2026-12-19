#requires -Version 5.1
<#
.SYNOPSIS
  统一编译 PlatformFoundation + MotionFlow，输出到同一目录 dist\app，并打成同一安装包安装到 {pf}\ZMotion。

.EXAMPLE
  .\scripts\build-unified-installer.ps1
  .\scripts\build-unified-installer.ps1 -SkipInstaller
  .\scripts\build-unified-installer.ps1 -DevOnly
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$RebuildNative,

    # 与 -SkipInstaller 相同：自包含 publish 到 dist\app，不打 Inno
    [switch]$DevOnly,

    # 编完 dist\app 但不打安装包
    [switch]$SkipInstaller,

    [string]$Iscc = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path $PSScriptRoot -Parent
. (Join-Path $RepoRoot "scripts\Build-FailTrap.ps1")
. (Join-Path $RepoRoot "scripts\Get-ZMotionPaths.ps1")
. (Join-Path $RepoRoot "scripts\Sync-UserConfig.ps1")
. (Join-Path $RepoRoot "scripts\Write-NativeArtifacts.ps1")

$PfRoot = $script:ZMotionPfRoot
$MfRoot = $script:ZMotionMfRoot
$AppDir = $script:ZMotionAppDir
$SetupDir = $script:ZMotionSetupDir
$WinRid = "win-x64"
$StudioTf = "net9.0-windows10.0.19041.0"

$appVersion = Get-ZMotionVersion
$appTag = Get-ZMotionTag
$versionFourPart = "$appVersion.0"

function Write-Step($msg) {
    Write-Host ""
    Write-Host "==> $msg" -ForegroundColor Cyan
}

function Find-ISCC([string]$Override) {
    if ($Override -and (Test-Path $Override)) { return $Override }
    foreach ($p in @(
        $env:ZMOTION_ISCC,
        $env:MOTIONFLOW_ISCC,
        $env:PLATFORM_ISCC,
        "D:\Program Files\Inno Setup 7\ISCC.exe",
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "${env:ProgramFiles}\Inno Setup 6\ISCC.exe"
    )) {
        if ($p -and (Test-Path $p)) { return $p }
    }
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

Write-Step "ZMotion unified build  v$appVersion  Configuration=$Configuration"

# --- native ---
Write-Step "PlatformFoundation native"
& (Join-Path $PfRoot "native\build-native.ps1") -Configuration $Configuration -Rebuild:$RebuildNative
if ($LASTEXITCODE -ne 0) { throw "PF native failed" }

Write-Step "MotionOperatorNative"
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" | Select-Object -First 1
if (-not $msbuild) { throw "MSBuild not found" }
& $msbuild (Join-Path $MfRoot "native\MotionOperatorNative\MotionOperatorNative.vcxproj") `
    /t:Build /p:Configuration=$Configuration /p:Platform=x64 /m
if ($LASTEXITCODE -ne 0) { throw "MotionOperatorNative failed" }

# --- always self-contained publish into dist\app（避免「缺少 .NET」：框架依赖 exe 要本机装运行时）---
$userCfgBackup = Backup-UserConfigDir -Dir (Join-Path $AppDir "config")

# -DevOnly = 只产出 dist\app，不打 Inno（与 -SkipInstaller 相同发布方式）
if ($DevOnly) { $SkipInstaller = $true }

# Full publish into ONE folder
Write-Step "Prepare $AppDir (self-contained)"
if (Test-Path $AppDir) { Remove-Item $AppDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $AppDir | Out-Null

Write-Step "dotnet publish PlatformConfig.Editor -> dist\app"
& dotnet publish (Join-Path $PfRoot "src\PlatformConfig.Editor\PlatformConfig.Editor.csproj") `
    -c $Configuration -o $AppDir -r $WinRid --self-contained true `
    /p:Platform=x64 /p:PublishReadyToRun=true /p:IncludeNativeLibrariesForSelfExtract=true
if ($LASTEXITCODE -ne 0) { throw "Editor publish failed" }

function Publish-Merge([string]$Proj, [string]$Label, [switch]$Optional) {
    if (-not (Test-Path $Proj)) { Write-Warning "skip $Label (missing project)"; return }
    Write-Step "dotnet publish $Label -> dist\app"
    $stage = Join-Path $script:ZMotionDistRoot ("stage-" + ($Label -replace '[^\w]', ''))
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    & dotnet publish $Proj -c $Configuration -o $stage -r $WinRid --self-contained true `
        /p:Platform=x64 /p:PublishReadyToRun=true
    if ($LASTEXITCODE -ne 0) {
        if ($Optional) { Write-Warning "$Label publish failed (optional, continue)"; return }
        throw "$Label publish failed"
    }
    Copy-Item (Join-Path $stage "*") $AppDir -Recurse -Force
}

Publish-Merge (Join-Path $PfRoot "src\PlatformMonitor.Viewer\PlatformMonitor.Viewer.csproj") "Viewer"
Publish-Merge (Join-Path $PfRoot "src\PlatformMotion.Operator\PlatformMotion.Operator.csproj") "Operator" -Optional
Publish-Merge (Join-Path $PfRoot "src\PlatformFoundation.LogViewer\PlatformFoundation.LogViewer.csproj") "LogViewer"

Write-Step "dotnet publish MotionFlow.Studio -> dist\app"
$studioStage = Join-Path $script:ZMotionDistRoot "stage-studio"
if (Test-Path $studioStage) { Remove-Item $studioStage -Recurse -Force }
& dotnet publish (Join-Path $MfRoot "src\MotionFlow.Studio\MotionFlow.Studio.csproj") `
    -c $Configuration -f $StudioTf -o $studioStage -r $WinRid --self-contained true `
    /p:PublishReadyToRun=true /p:IncludeNativeLibrariesForSelfExtract=true /p:SkipMotionNativeBuild=true
if ($LASTEXITCODE -ne 0) { throw "Studio publish failed" }

# MAUI/WinUI 自包含会带上 WindowsBase 等 stub（十几 KB），若 Force 覆盖进同一目录，
# 会毁掉先前 WPF 应用真正的 WindowsDesktop 程序集 → Editor/Viewer/LogViewer 一启动就 CLR 崩溃。
function Merge-StudioIntoAppDir([string]$SrcRoot, [string]$DestRoot) {
    $skipped = 0
    Get-ChildItem $SrcRoot -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($SrcRoot.Length).TrimStart('\', '/')
        $dest = Join-Path $DestRoot $rel
        $destDir = Split-Path $dest -Parent
        if (-not (Test-Path $destDir)) { New-Item -ItemType Directory -Force -Path $destDir | Out-Null }
        if (Test-Path $dest) {
            $existLen = (Get-Item $dest).Length
            # 已有更大文件（典型：真 WPF WindowsBase ~2MB vs MAUI stub ~16KB）则保留
            if ($existLen -gt $_.Length -and $_.Extension -match '\.(dll|exe)$') {
                $skipped++
                return
            }
        }
        Copy-Item $_.FullName $dest -Force
    }
    if ($skipped -gt 0) {
        Write-Host "  Studio merge: kept $skipped existing larger assembly(ies) (WPF over MAUI stubs)" -ForegroundColor DarkYellow
    }
}
Merge-StudioIntoAppDir -SrcRoot $studioStage -DestRoot $AppDir

# 再从任一 WPF stage 强制回填 WindowsDesktop 关键程序集（双保险）
$wpfStage = $null
foreach ($cand in @("stage-Viewer", "stage-LogViewer", "stage-Operator")) {
    $p = Join-Path $script:ZMotionDistRoot $cand
    if (Test-Path (Join-Path $p "WindowsBase.dll")) { $wpfStage = $p; break }
}
if ($wpfStage) {
    $wpfNames = @(
        "WindowsBase.dll", "PresentationCore.dll", "PresentationFramework.dll",
        "PresentationFramework.Aero2.dll", "PresentationFramework-SystemCore.dll",
        "PresentationUI.dll", "ReachFramework.dll", "System.Windows.dll",
        "System.Xaml.dll", "UIAutomationClient.dll", "UIAutomationClientSideProviders.dll",
        "UIAutomationProvider.dll", "UIAutomationTypes.dll", "WindowsFormsIntegration.dll",
        "DirectWriteForwarder.dll"
    )
    foreach ($wn in $wpfNames) {
        $src = Join-Path $wpfStage $wn
        if (Test-Path $src) { Copy-Item $src (Join-Path $AppDir $wn) -Force }
    }
    Write-Host "  Restored WindowsDesktop assemblies from $(Split-Path $wpfStage -Leaf)" -ForegroundColor DarkGray
}

Write-Step "Bundle native DLLs into dist\app"
$natives = @(
    (Join-Path $PfRoot "native\PlatformConfig\x64\$Configuration\PlatformConfig.dll"),
    (Join-Path $PfRoot "native\PlatformMonitorClient\x64\$Configuration\PlatformMonitorClient.dll"),
    (Join-Path $PfRoot "native\PlatformMonitorHost\x64\$Configuration\PlatformMonitor.exe"),
    (Join-Path $MfRoot "native\MotionOperatorNative\x64\$Configuration\MotionOperatorNative.dll")
)
foreach ($n in $natives) {
    if (-not (Test-Path $n)) { throw "Missing $n" }
    Copy-Item $n $AppDir -Force
}
Write-NativeArtifactSummary -Paths $natives -Heading "Bundled into dist\app"

& (Join-Path $PfRoot "scripts\bundle-zmotion-dlls.ps1") -DestDir $AppDir
$zaux = Join-Path $MfRoot "native\third_party\zmotion"
foreach ($zm in @("zauxdll.dll", "zmotion.dll")) {
    $p = Join-Path $zaux $zm
    if (Test-Path $p) { Copy-Item $p $AppDir -Force }
}

Write-Step "Bundle config + samples"
$configSrc = Join-Path $PfRoot "config\appsettings.json"
$configDest = Join-Path $AppDir "config"
Sync-UserConfigFiles -SourceAppsettings $configSrc -DestConfigDir $configDest
Restore-UserConfigDir -Dir $configDest -Backup $userCfgBackup
$env:PLATFORM_CONFIG_EDITOR_EXE = Join-Path $AppDir "PlatformConfig.Editor.exe"
Merge-AppsettingsMissingKeys -TemplatePath $configSrc -DestPath (Join-Path $configDest "appsettings.json")
Remove-Item Env:PLATFORM_CONFIG_EDITOR_EXE -ErrorAction SilentlyContinue

$samples = Join-Path $MfRoot "samples"
if (Test-Path $samples) {
    Copy-Item $samples (Join-Path $AppDir "samples") -Recurse -Force
}

Set-Content -Path (Join-Path $AppDir "VERSION.txt") -Encoding UTF8 -Value @(
    "ZMotion $appTag"
    "Version: $appVersion"
    "Tag: $appTag"
    "Build: $(Get-Date -Format o)"
    "Self-contained: yes"
    "RID: $WinRid"
    "Apps: Studio + Config Editor + Monitor + Viewer (+ Operator/LogViewer)"
)

if ($SkipInstaller) {
    Write-Host "Skip installer (-SkipInstaller). App dir: $AppDir" -ForegroundColor Yellow
    exit 0
}

$isccPath = Find-ISCC $Iscc
if (-not $isccPath) {
    throw "未找到 ISCC.exe。安装 Inno Setup 或设置 ZMOTION_ISCC / MOTIONFLOW_ISCC"
}

Write-Step "Inno Setup -> dist\setup\ZMotion-Setup-$appTag.exe"
New-Item -ItemType Directory -Force -Path $SetupDir | Out-Null
$iss = Join-Path $RepoRoot "installer\ZMotion.iss"
& $isccPath (Resolve-Path $iss).Path `
    "/DAppVersion=$appVersion" `
    "/DAppTag=$appTag" `
    "/DVersionFourPart=$versionFourPart" `
    "/DPublishDir=$((Resolve-Path $AppDir).Path)" `
    "/DOutputDir=$((Resolve-Path $SetupDir).Path)"
if ($LASTEXITCODE -ne 0) { throw "ISCC failed" }

$setupExe = Join-Path $SetupDir "ZMotion-Setup-$appTag.exe"
Write-Host ""
Write-Host "Done." -ForegroundColor Green
Write-Host "  Unified app:  $AppDir"
Write-Host "  Installer:    $setupExe"
Write-Host "  Install dir:  {ProgramFiles}\ZMotion  (同一目录共享 DLL/config)"
