#requires -Version 5.1
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$RebuildNative
)

$Root = Split-Path $PSScriptRoot -Parent
$ZMotionRoot = Split-Path $Root -Parent
. (Join-Path $ZMotionRoot "scripts\Build-FailTrap.ps1")
. (Join-Path $ZMotionRoot "scripts\Sync-UserConfig.ps1")

function Write-Step($msg) {
    Write-Host ""
    Write-Host "==> $msg" -ForegroundColor Cyan
}

Write-Step "Native build ($Configuration)$(if ($RebuildNative) { ' [Rebuild]' })"
& (Join-Path $Root "native\build-native.ps1") -Configuration $Configuration -Rebuild:$RebuildNative
if ($LASTEXITCODE -ne 0) { throw "Native build failed." }

$stage = Join-Path $Root "dist\stage"
$stageMon = Join-Path $Root "dist\stage-monitor"
$stageOp = Join-Path $Root "dist\stage-operator"
$out = Join-Path $Root "dist\PlatformFoundation-$Configuration-win-x64"

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
if (Test-Path $stageMon) { Remove-Item -Recurse -Force $stageMon }
if (Test-Path $stageOp) { Remove-Item -Recurse -Force $stageOp }

Write-Step "dotnet publish (framework-dependent portable)"
dotnet publish (Join-Path $Root "src\PlatformConfig.Editor\PlatformConfig.Editor.csproj") `
    -c $Configuration -p:Platform=x64 -r win-x64 --self-contained false -o $stage
if ($LASTEXITCODE -ne 0) { throw "Editor publish failed." }

dotnet publish (Join-Path $Root "src\PlatformMonitor.Viewer\PlatformMonitor.Viewer.csproj") `
    -c $Configuration -p:Platform=x64 -r win-x64 --self-contained false -o $stageMon
if ($LASTEXITCODE -ne 0) { throw "Viewer publish failed." }

dotnet publish (Join-Path $Root "src\PlatformFoundation.LogViewer\PlatformFoundation.LogViewer.csproj") `
    -c $Configuration -p:Platform=x64 -r win-x64 --self-contained false -o $stageMon
if ($LASTEXITCODE -ne 0) { throw "LogViewer publish failed." }

dotnet publish (Join-Path $Root "src\PlatformMotion.Operator\PlatformMotion.Operator.csproj") `
    -c $Configuration -p:Platform=x64 -r win-x64 --self-contained false -o $stageOp
if ($LASTEXITCODE -ne 0) { throw "Operator publish failed." }

$userCfgBackup = Backup-UserConfigDir -Dir (Join-Path $out "config")
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force -Path $out | Out-Null
Copy-Item -Path (Join-Path $stage "*") -Destination $out -Force
Copy-Item -Path (Join-Path $stageMon "*") -Destination $out -Force
Copy-Item -Path (Join-Path $stageOp "*") -Destination $out -Force
$configDest = Join-Path $out "config"
Sync-UserConfigFiles -SourceAppsettings (Join-Path $Root "config\appsettings.json") -DestConfigDir $configDest
Restore-UserConfigDir -Dir $configDest -Backup $userCfgBackup
Copy-Item (Join-Path $Root "README.md") (Join-Path $out "README.md") -Force

Write-Step "Bundle ZMotion runtime (zauxdll.dll / zmotion.dll)"
& (Join-Path $PSScriptRoot "bundle-zmotion-dlls.ps1") -DestDir $out

Write-Host ""
Write-Host "Done: $out" -ForegroundColor Green