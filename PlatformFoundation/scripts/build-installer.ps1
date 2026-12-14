#requires -Version 5.1
<#
.SYNOPSIS
  自包含 publish + Inno Setup 安装包（版本来自根目录 VERSION）。

.EXAMPLE
  .\scripts\build-installer.ps1
  .\scripts\build-installer.ps1 -Configuration Debug
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$RebuildNative,

    [string]$Iscc = ""
)

$Root = Split-Path $PSScriptRoot -Parent
$ZMotionRoot = Split-Path $Root -Parent
. (Join-Path $ZMotionRoot "scripts\Build-FailTrap.ps1")
. (Join-Path $ZMotionRoot "scripts\Sync-UserConfig.ps1")
. (Join-Path $ZMotionRoot "scripts\Write-NativeArtifacts.ps1")
$WinRid = "win-x64"
$editorProj = Join-Path $Root "src\PlatformConfig.Editor\PlatformConfig.Editor.csproj"
$versionFile = Join-Path $Root "VERSION"
$publishDir = Join-Path $Root "dist\installer-publish"
$setupOutDir = Join-Path $Root "dist\setup"
$issFile = Join-Path $Root "installer\PlatformConfigEditor.iss"
$configSrc = Join-Path $Root "config\appsettings.json"
$innoConfig = Join-Path $Root "installer\inno.config.ps1"
if (Test-Path $innoConfig) { . $innoConfig }

function Write-Step($msg) {
    Write-Host ""
    Write-Host "==> $msg" -ForegroundColor Cyan
}

function Find-ISCC {
    param([string]$Override)
    if ($Override -and (Test-Path $Override)) { return $Override }
    if ($env:PLATFORM_ISCC -and (Test-Path $env:PLATFORM_ISCC)) { return $env:PLATFORM_ISCC }
    if ((Test-Path variable:PlatformIscc) -and (Test-Path $PlatformIscc)) { return $PlatformIscc }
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

if (-not (Test-Path $versionFile)) { throw "Missing VERSION at $versionFile" }
$appVersion = (Get-Content $versionFile -Raw).Trim()
if ($appVersion -notmatch '^(\d+)\.(\d+)\.(\d+)$') { throw "VERSION must be x.y.z" }
$versionFourPart = "$appVersion.0"

$isccPath = Find-ISCC -Override $Iscc
if (-not $isccPath) {
    throw @"
未找到 ISCC.exe。请安装 Inno Setup 6/7，或编辑 installer\inno.config.ps1 / 设置 PLATFORM_ISCC
"@
}

Write-Step "Build native ($Configuration)$(if ($RebuildNative) { ' [Rebuild]' })"
& (Join-Path $Root "native\build-native.ps1") -Configuration $Configuration -Rebuild:$RebuildNative
if ($LASTEXITCODE -ne 0) { throw "Native build failed." }

Write-Step "dotnet publish (self-contained, $WinRid)"
$configSubBefore = Join-Path $publishDir "config"
$userCfgBackup = Backup-UserConfigDir -Dir $configSubBefore
if (Test-Path $publishDir) { Remove-Item -Recurse -Force $publishDir }
New-Item -ItemType Directory -Force -Path $publishDir | Out-Null

dotnet publish $editorProj `
    -c $Configuration `
    -o $publishDir `
    -r $WinRid `
    --self-contained true `
    /p:Platform=x64 `
    /p:PublishReadyToRun=true `
    /p:IncludeNativeLibrariesForSelfExtract=true
if ($LASTEXITCODE -ne 0) { throw "dotnet publish failed." }

$viewerProj = Join-Path $Root "src\PlatformMonitor.Viewer\PlatformMonitor.Viewer.csproj"
$viewerStage = Join-Path $Root "dist\installer-viewer-stage"
Write-Step "dotnet publish PlatformMonitor.Viewer (self-contained)"
if (Test-Path $viewerStage) { Remove-Item -Recurse -Force $viewerStage }
dotnet publish $viewerProj `
    -c $Configuration `
    -o $viewerStage `
    -r $WinRid `
    --self-contained true `
    /p:Platform=x64 `
    /p:PublishReadyToRun=true
if ($LASTEXITCODE -ne 0) { throw "Monitor.Viewer publish failed." }
Copy-Item -Path (Join-Path $viewerStage "*") -Destination $publishDir -Recurse -Force

$operatorProj = Join-Path $Root "src\PlatformMotion.Operator\PlatformMotion.Operator.csproj"
$operatorStage = Join-Path $Root "dist\installer-operator-stage"
Write-Step "dotnet publish PlatformMotion.Operator (self-contained)"
if (Test-Path $operatorStage) { Remove-Item -Recurse -Force $operatorStage }
dotnet publish $operatorProj `
    -c $Configuration `
    -o $operatorStage `
    -r $WinRid `
    --self-contained true `
    /p:Platform=x64 `
    /p:PublishReadyToRun=true
if ($LASTEXITCODE -ne 0) { throw "PlatformMotion.Operator publish failed." }
Copy-Item -Path (Join-Path $operatorStage "*") -Destination $publishDir -Recurse -Force

$logViewerProj = Join-Path $Root "src\PlatformFoundation.LogViewer\PlatformFoundation.LogViewer.csproj"
Write-Step "dotnet publish PlatformFoundation.LogViewer (self-contained)"
dotnet publish $logViewerProj `
    -c $Configuration `
    -o $publishDir `
    -r $WinRid `
    --self-contained true `
    /p:Platform=x64 `
    /p:PublishReadyToRun=true
if ($LASTEXITCODE -ne 0) { throw "LogViewer publish failed." }

Write-Step "Bundle native DLL and config"
$nativeDll = Join-Path $Root "native\PlatformConfig\x64\$Configuration\PlatformConfig.dll"
if (-not (Test-Path $nativeDll)) { throw "Missing $nativeDll" }
Copy-Item $nativeDll (Join-Path $publishDir "PlatformConfig.dll") -Force
$monitorExe = Join-Path $Root "native\PlatformMonitorHost\x64\$Configuration\PlatformMonitor.exe"
$monitorCli = Join-Path $Root "native\PlatformMonitorClient\x64\$Configuration\PlatformMonitorClient.dll"
if (Test-Path $monitorExe) { Copy-Item $monitorExe (Join-Path $publishDir "PlatformMonitor.exe") -Force }
if (Test-Path $monitorCli) { Copy-Item $monitorCli (Join-Path $publishDir "PlatformMonitorClient.dll") -Force }
Write-NativeArtifactSummary -Paths @($nativeDll, $monitorExe, $monitorCli) -Heading "Bundled into installer-publish"

$configDest = Join-Path $publishDir "config"
Write-Step "Bundle config (user files preserved by default)"
Sync-UserConfigFiles -SourceAppsettings $configSrc -DestConfigDir $configDest
Restore-UserConfigDir -Dir $configDest -Backup $userCfgBackup
$env:PLATFORM_CONFIG_EDITOR_EXE = Join-Path $publishDir "PlatformConfig.Editor.exe"
Merge-AppsettingsMissingKeys -TemplatePath $configSrc -DestPath (Join-Path $configDest "appsettings.json")
Remove-Item Env:PLATFORM_CONFIG_EDITOR_EXE -ErrorAction SilentlyContinue
Copy-Item (Join-Path $Root "README.md") (Join-Path $publishDir "README.md") -Force

Set-Content -Path (Join-Path $publishDir "VERSION.txt") -Encoding UTF8 -Value @(
    "Platform Foundation $appVersion"
    "Build: $(Get-Date -Format o)"
    "Self-contained: yes"
    "RID: $WinRid"
)

Write-Step "Bundle ZMotion runtime (zauxdll.dll / zmotion.dll)"
& (Join-Path $PSScriptRoot "bundle-zmotion-dlls.ps1") -DestDir $publishDir

Write-Step "Pack: Inno Setup (v$appVersion)"
New-Item -ItemType Directory -Force -Path $setupOutDir | Out-Null
$publishDirFull = (Resolve-Path $publishDir).Path
$setupOutFull = (Resolve-Path $setupOutDir).Path
$issFull = (Resolve-Path $issFile).Path

& $isccPath $issFull `
    "/DAppVersion=$appVersion" `
    "/DVersionFourPart=$versionFourPart" `
    "/DPublishDir=$publishDirFull" `
    "/DOutputDir=$setupOutFull"

if ($LASTEXITCODE -ne 0) { throw "ISCC failed (exit $LASTEXITCODE)" }

$setupExe = Join-Path $setupOutFull "PlatformFoundation-Setup-$appVersion.exe"
Write-Host ""
Write-Host "Done." -ForegroundColor Green
Write-Host "  Publish: $publishDirFull"
Write-Host "  Setup:   $setupExe"