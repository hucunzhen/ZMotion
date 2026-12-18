# Build & run PvtTrajectoryPlanTest (requires VS MSBuild on PATH or Developer PowerShell).
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$native = Split-Path -Parent $root
$sln = Join-Path $native "PlatformFoundation.sln"
$exe = Join-Path $PSScriptRoot "x64\Release\PvtTrajectoryPlanTest.exe"

function Find-MsBuild {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $install = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -property installationPath
        if ($install) {
            $msb = Join-Path $install "MSBuild\Current\Bin\MSBuild.exe"
            if (Test-Path $msb) { return $msb }
        }
    }
    return $null
}

$msbuild = Find-MsBuild
if (-not $msbuild) {
    Write-Error "MSBuild not found. Open 'Developer PowerShell for VS' and run: msbuild `"$sln`" /t:PvtTrajectoryPlanTest /p:Configuration=Release /p:Platform=x64"
}

& $msbuild $sln /t:PvtTrajectoryPlanTest /p:Configuration=Release /p:Platform=x64 /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if (-not (Test-Path $exe)) {
    Write-Error "Missing $exe"
}
& $exe
exit $LASTEXITCODE