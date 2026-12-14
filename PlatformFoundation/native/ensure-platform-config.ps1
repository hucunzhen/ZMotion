param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug"
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$dll = Join-Path $root "PlatformConfig\x64\$Configuration\PlatformConfig.dll"
if (Test-Path $dll) { exit 0 }
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    Write-Error "vswhere not found — install Visual Studio with MSBuild, or run native\build-native.ps1"
}
$msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" | Select-Object -First 1
if (-not $msbuild) {
    Write-Error "MSBuild not found — install Visual Studio C++ workload, or run native\build-native.ps1"
}
$vcx = Join-Path $root "PlatformConfig\PlatformConfig.vcxproj"
& $msbuild $vcx /p:Configuration=$Configuration /p:Platform=x64 /v:m
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if (-not (Test-Path $dll)) {
    Write-Error "Build finished but missing: $dll"
}
Write-Host "OK: $dll"