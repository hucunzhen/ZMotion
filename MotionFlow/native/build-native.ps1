param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [ValidateSet("Debug", "Release")]
    [string]$StudioConfiguration = "",

    [switch]$Rebuild
)

if ([string]::IsNullOrWhiteSpace($StudioConfiguration)) {
    $StudioConfiguration = $Configuration
}

$ZMotionRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. (Join-Path $ZMotionRoot "scripts\Build-FailTrap.ps1")
. (Join-Path $ZMotionRoot "scripts\Write-NativeArtifacts.ps1")

function Get-InstalledPlatformToolset {
    param([string]$VisualStudioPath)
    $toolsetRoot = Join-Path $VisualStudioPath "MSBuild\Microsoft\VC\v180\Platforms\x64\PlatformToolsets"
    if (-not (Test-Path $toolsetRoot)) {
        $toolsetRoot = Join-Path $VisualStudioPath "MSBuild\Microsoft\VC\v170\Platforms\x64\PlatformToolsets"
    }
    foreach ($name in @("v145", "v143", "v142", "v141")) {
        $props = Join-Path $toolsetRoot "$name\Toolset.props"
        if (Test-Path $props) {
            return $name
        }
    }
    return $null
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    Write-Error "vswhere not found. Install Visual Studio with C++ Desktop workload."
    exit 1
}
$vsPath = & $vswhere -latest -property installationPath
$msbuild = Join-Path $vsPath "MSBuild\Current\Bin\MSBuild.exe"
$proj = Join-Path $PSScriptRoot "MotionOperatorNative\MotionOperatorNative.vcxproj"
$outDir = Join-Path $PSScriptRoot "MotionOperatorNative\x64\$Configuration"

$toolset = Get-InstalledPlatformToolset -VisualStudioPath $vsPath
if (-not $toolset) {
    Write-Error @"
未检测到 MSVC 平台工具集 (v145/v143/...).
请在 Visual Studio Installer 中为当前 VS 勾选:
  「使用 C++ 的桌面开发」→ MSVC v145 (或 v143) x64/x86 生成工具
"@
    exit 1
}
Write-Host "Using PlatformToolset=$toolset"

$pfScript = Join-Path $PSScriptRoot "..\..\PlatformFoundation\native\build-native.ps1"
if (Test-Path $pfScript) {
    Write-Host "Building PlatformFoundation native (full sln: Config + Monitor + Client) ..."
    & $pfScript -Configuration $Configuration -Rebuild:$Rebuild
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$msbTarget = if ($Rebuild) { "Rebuild" } else { "Build" }
Write-Host "MSBuild /t:$msbTarget MotionOperatorNative  Configuration=$Configuration"
& $msbuild $proj /t:$msbTarget /p:Configuration=$Configuration /p:Platform=x64 /p:PlatformToolset=$toolset /m
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$dll = Join-Path $outDir "MotionOperatorNative.dll"
$studioRoots = @(
    Join-Path $PSScriptRoot "..\src\MotionFlow.Studio\bin\$StudioConfiguration\net9.0-windows10.0.19041.0"
    Join-Path $PSScriptRoot "..\src\MotionFlow.Studio\bin\x64\$StudioConfiguration\net9.0-windows10.0.19041.0"
)
if (Test-Path $dll) {
    $legacyOut = Join-Path $PSScriptRoot "..\x64\$Configuration\MotionOperatorNative.dll"
    $legacyDir = Split-Path $legacyOut -Parent
    New-Item -ItemType Directory -Force -Path $legacyDir | Out-Null
    Copy-Item $dll $legacyOut -Force
    Write-Host "Synced DLL to $legacyOut"

    foreach ($studioBin in $studioRoots) {
        foreach ($sub in @("win-x64", "win10-x64", "")) {
            $studioOut = if ($sub) { Join-Path $studioBin $sub } else { $studioBin }
            if (-not (Test-Path (Split-Path $studioOut -Parent)) -and $sub -eq "") { continue }
            New-Item -ItemType Directory -Force -Path $studioOut | Out-Null
            Copy-Item $dll (Join-Path $studioOut "MotionOperatorNative.dll") -Force
            $zmotionDir = Join-Path $PSScriptRoot "third_party\zmotion"
            foreach ($zm in @("zauxdll.dll", "zmotion.dll")) {
                $srcZ = Join-Path $zmotionDir $zm
                if (Test-Path $srcZ) {
                    Copy-Item $srcZ (Join-Path $studioOut $zm) -Force
                }
            }
            $pfRoot = Join-Path $PSScriptRoot "..\..\PlatformFoundation\native"
            foreach ($pf in @("PlatformConfig", "PlatformMonitorClient")) {
                $src = Join-Path $pfRoot "$pf\x64\$Configuration\$pf.dll"
                if (Test-Path $src) { Copy-Item $src (Join-Path $studioOut "$pf.dll") -Force }
            }
            $cfgJson = Join-Path $PSScriptRoot "..\..\PlatformFoundation\config\appsettings.json"
            if (Test-Path $cfgJson) {
                $cfgDir = Join-Path $studioOut "config"
                New-Item -ItemType Directory -Force -Path $cfgDir | Out-Null
                Copy-Item $cfgJson (Join-Path $cfgDir "appsettings.json.example") -Force
            }
            Write-Host "Copied DLL to $studioOut"
        }
    }
} else {
    Write-Error "Native DLL not found: $dll"
    exit 1
}

$nativeStamp = @($dll)
foreach ($pf in @("PlatformConfig", "PlatformMonitorClient")) {
    $p = Join-Path $PSScriptRoot "..\..\PlatformFoundation\native\$pf\x64\$Configuration\$pf.dll"
    if (Test-Path $p) { $nativeStamp += $p }
}
Write-NativeArtifactSummary -Paths $nativeStamp -Heading "MotionFlow native outputs"