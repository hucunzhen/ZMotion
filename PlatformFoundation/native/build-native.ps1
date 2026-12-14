param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [switch]$Rebuild
)
$root = $PSScriptRoot
$ZMotionRoot = Split-Path (Split-Path $root -Parent) -Parent
. (Join-Path $ZMotionRoot "scripts\Build-FailTrap.ps1")
. (Join-Path $ZMotionRoot "scripts\Write-NativeArtifacts.ps1")
$sln = Join-Path $root "PlatformFoundation.sln"
$msbuild = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe | Select-Object -First 1
if (-not $msbuild) { throw "MSBuild not found" }
$msbTarget = if ($Rebuild) { "Rebuild" } else { "Build" }
Write-Host "MSBuild /t:$msbTarget  Configuration=$Configuration  Platform=x64"
& $msbuild $sln /t:$msbTarget /p:Configuration=$Configuration /p:Platform=x64 /m
if ($LASTEXITCODE -ne 0) {
    Write-Error "MSBuild failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}
$required = @(
    (Join-Path $root "PlatformConfig\x64\$Configuration\PlatformConfig.dll"),
    (Join-Path $root "PlatformMonitorHost\x64\$Configuration\PlatformMonitor.exe"),
    (Join-Path $root "PlatformMonitorClient\x64\$Configuration\PlatformMonitorClient.dll")
)
foreach ($p in $required) {
    if (-not (Test-Path $p)) { throw "Native build incomplete, missing: $p" }
}
$monDir = Join-Path $root "PlatformMonitorHost\x64\$Configuration"
$cfgDll = Join-Path $root "PlatformConfig\x64\$Configuration\PlatformConfig.dll"
Copy-Item $cfgDll $monDir -Force
Write-Host "Copied PlatformConfig.dll -> $monDir"
Write-NativeArtifactSummary -Paths $required