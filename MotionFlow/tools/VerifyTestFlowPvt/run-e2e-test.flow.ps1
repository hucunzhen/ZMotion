# Real flow E2E: rebuild native + Monitor, run test.flow.json, measure TCP speed.
$ErrorActionPreference = "Stop"
Get-Process VerifyTestFlowPvt -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Seconds 1
$ZMotionRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$PfNative = Join-Path $ZMotionRoot "PlatformFoundation\native"
$MotionFlow = Join-Path $ZMotionRoot "MotionFlow"
$FlowPath = Join-Path $MotionFlow "samples\test.flow.json"
$ConfigRoot = Join-Path $ZMotionRoot "PlatformFoundation"
$MonitorExe = Join-Path $PfNative "PlatformMonitorHost\x64\Release\PlatformMonitor.exe"
$Appsettings = Join-Path $ConfigRoot "config\appsettings.json"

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
if (-not $msbuild) { throw "MSBuild not found" }

$sln = Join-Path $PfNative "PlatformFoundation.sln"
Write-Host ">> Build PlatformZMotion + PlatformMonitorHost (Release)..."
& $msbuild $sln /t:PlatformZMotion`;PlatformMonitorHost /p:Configuration=Release /p:Platform=x64 /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host ">> Build MotionOperatorNative (Release)..."
& $msbuild (Join-Path $MotionFlow "native\MotionOperatorNative\MotionOperatorNative.vcxproj") /p:Configuration=Release /p:Platform=x64 /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host ">> Build VerifyTestFlowPvt + Runner..."
Push-Location $MotionFlow
dotnet build "tools\VerifyTestFlowPvt\VerifyTestFlowPvt.csproj" -c Release -p:Platform=x64 -v:q
if ($LASTEXITCODE -ne 0) { Pop-Location; exit $LASTEXITCODE }
dotnet build "src\MotionFlow.Runner\MotionFlow.Runner.csproj" -c Release -p:Platform=x64 -v:q
if ($LASTEXITCODE -ne 0) { Pop-Location; exit $LASTEXITCODE }
$nativeDll = Join-Path $MotionFlow "native\MotionOperatorNative\x64\Release\MotionOperatorNative.dll"
$runnerDir = Join-Path $MotionFlow "src\MotionFlow.Runner\bin\x64\Release\net9.0\win-x64"
if (-not (Test-Path $runnerDir)) {
    $runnerDir = (Get-ChildItem (Join-Path $MotionFlow "src\MotionFlow.Runner\bin") -Directory -Recurse -Filter "win-x64" | Select-Object -First 1).FullName
}
Copy-Item $nativeDll (Join-Path $runnerDir "MotionOperatorNative.dll") -Force
$zauxDir = Join-Path $MotionFlow "native\third_party\zmotion"
$monRelease = Split-Path $MonitorExe -Parent
Get-Process PlatformMonitor -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Seconds 1
foreach ($dll in @("zauxdll.dll", "zmotion.dll")) {
    $src = Join-Path $zauxDir $dll
    if (Test-Path $src) { Copy-Item $src $monRelease -Force }
}
$verifyExe = Get-ChildItem (Join-Path $MotionFlow "tools\VerifyTestFlowPvt\bin") -Filter VerifyTestFlowPvt.exe -Recurse |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $verifyExe) { throw "VerifyTestFlowPvt.exe not built" }
$verifyOut = $verifyExe.DirectoryName
if ($verifyOut) {
    $pfRelease = Join-Path $PfNative "PlatformConfig\x64\Release"
    $pmcRelease = Join-Path $PfNative "PlatformMonitorClient\x64\Release"
    $dllPairs = @(
        @((Join-Path $MotionFlow "native\MotionOperatorNative\x64\Release\MotionOperatorNative.dll"), "MotionOperatorNative.dll"),
        @((Join-Path $pmcRelease "PlatformMonitorClient.dll"), "PlatformMonitorClient.dll"),
        @((Join-Path $pfRelease "PlatformConfig.dll"), "PlatformConfig.dll"),
        @((Join-Path $runnerDir "zauxdll.dll"), "zauxdll.dll"),
        @((Join-Path $runnerDir "zmotion.dll"), "zmotion.dll")
    )
    foreach ($pair in $dllPairs) {
        if (Test-Path $pair[0]) { Copy-Item $pair[0] (Join-Path $verifyOut $pair[1]) -Force }
    }
}
Pop-Location

$env:PLATFORM_FOUNDATION_HOME = $ConfigRoot
$env:ZMOTION_CONFIG_ROOT = $ConfigRoot
$env:MOTIONFLOW_E2E = "1"
if (Test-Path $Appsettings) {
    $env:MOTIONFLOW_APPSETTINGS = (Resolve-Path $Appsettings).Path
}

$zsimu = "D:\Zmotion\RTSys\zsimu\zsimu.exe"
if (-not (Get-Process zsimu -ErrorAction SilentlyContinue) -and (Test-Path $zsimu)) {
    Start-Process -FilePath $zsimu -WorkingDirectory (Split-Path $zsimu) -WindowStyle Minimized
    Write-Host ">> Started zsimu, waiting 8s..."
    Start-Sleep -Seconds 8
}

# Restart Monitor so it loads freshly built PlatformZMotion.lib
Get-Process PlatformMonitor -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Seconds 1
$monArgs = @()
if (Test-Path $Appsettings) { $monArgs += "--config", $Appsettings }
Start-Process -FilePath $MonitorExe -ArgumentList $monArgs -WindowStyle Minimized
Write-Host ">> Started PlatformMonitor, waiting 3s..."
Start-Sleep -Seconds 3

Write-Host ">> Static checks (flow semantics + PvtTrajectoryPlanTest)..."
& $verifyExe.FullName "--static-only" $FlowPath
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host ">> Run real flow E2E: $FlowPath"
& $verifyExe.FullName $FlowPath
exit $LASTEXITCODE