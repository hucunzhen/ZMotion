#requires -Version 5.1
<#
.SYNOPSIS
  MotionFlow 一键打包：Native DLL + dotnet publish + 输出 zip。

.EXAMPLE
  .\package.ps1
  .\package.ps1 -SelfContained
  .\package.ps1 -SkipNative -Configuration Debug
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [switch]$SelfContained,

    [switch]$SkipNative,

    [switch]$RebuildNative
)

$Root = $PSScriptRoot
$ZMotionRoot = Split-Path $Root -Parent
. (Join-Path $ZMotionRoot "scripts\Build-FailTrap.ps1")
. (Join-Path $ZMotionRoot "scripts\Write-NativeArtifacts.ps1")
$DistRoot = Join-Path $Root "dist"
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$WinRid = "win-x64"
$Flavor = if ($SelfContained) { "$WinRid-selfcontained" } else { "$WinRid-framework" }
$ArchiveBase = "MotionFlow-$Configuration-$Flavor-$Stamp"
$Staging = Join-Path $DistRoot $ArchiveBase
$ZipPath = Join-Path $DistRoot "$ArchiveBase.zip"

function Write-Step($msg) {
    Write-Host ""
    Write-Host "==> $msg" -ForegroundColor Cyan
}

New-Item -ItemType Directory -Force -Path $DistRoot | Out-Null
if (Test-Path $Staging) {
    Remove-Item -Recurse -Force $Staging
}
New-Item -ItemType Directory -Force -Path $Staging | Out-Null

$studioProj = Join-Path $Root "src\MotionFlow.Studio\MotionFlow.Studio.csproj"
$samplesDir = Join-Path $Root "samples"
$nativeDllName = "MotionOperatorNative.dll"

if (-not $SkipNative) {
    Write-Step "Build native ($Configuration x64)"
    $buildNative = Join-Path $Root "native\build-native.ps1"
    if (-not (Test-Path $buildNative)) {
        throw "Missing $buildNative"
    }
    & $buildNative -Configuration $Configuration -StudioConfiguration $Configuration -Rebuild:$RebuildNative
    if ($LASTEXITCODE -ne 0) {
        throw "Native build failed (exit $LASTEXITCODE). Install VS C++ workload or use -SkipNative."
    }
} else {
    Write-Host "Skipping native build (-SkipNative)." -ForegroundColor Yellow
}

Write-Step "dotnet publish Studio ($Configuration)"
$publishArgs = @(
    "publish", $studioProj,
    "-c", $Configuration,
    "-f", "net9.0-windows10.0.19041.0",
    "-o", $Staging,
    "-r", $WinRid,
    "/p:PublishReadyToRun=true"
)
if ($SelfContained) {
    $publishArgs += @("--self-contained", "true")
} else {
    $publishArgs += @("--self-contained", "false")
}

& dotnet @publishArgs
if ($LASTEXITCODE -ne 0) {
    throw "dotnet publish failed (exit $LASTEXITCODE)"
}

Write-Step "Ensure $nativeDllName in package"
$nativePrimary = Join-Path $Root "native\MotionOperatorNative\x64\$Configuration\$nativeDllName"
$nativeFallback = Join-Path $Root "src\MotionFlow.Studio\bin\$Configuration\net9.0-windows10.0.19041.0\$WinRid\$nativeDllName"
if (-not (Copy-NativeArtifact -Source $nativePrimary -DestinationFolder $Staging -FallbackSource $nativeFallback -ArtifactName $nativeDllName)) {
    throw "Missing $nativeDllName — run without -SkipNative."
}
Write-NativeArtifactSummary -Paths @(Join-Path $Staging $nativeDllName)

Write-Step "Bundle samples & docs"
if (Test-Path $samplesDir) {
    Copy-Item $samplesDir (Join-Path $Staging "samples") -Recurse -Force
}
$readme = Join-Path $Root "README.md"
if (Test-Path $readme) {
    Copy-Item $readme (Join-Path $Staging "README.md") -Force
}
$repoVersion = ""
$versionPath = Join-Path $Root "VERSION"
if (Test-Path $versionPath) {
    $repoVersion = (Get-Content $versionPath -Raw).Trim()
}
$verFile = Join-Path $Staging "VERSION.txt"
@(
    "MotionFlow package"
    "Version: $repoVersion"
    "Built: $(Get-Date -Format o)"
    "Configuration: $Configuration"
    "Runtime: $Flavor"
    "Native skipped: $SkipNative"
) | Set-Content -Path $verFile -Encoding UTF8

if (-not $SelfContained) {
    $rtNote = Join-Path $Staging "REQUIRES_DOTNET9.txt"
    "需要安装 .NET 9 Desktop Runtime (Windows x64): https://dotnet.microsoft.com/download/dotnet/9.0" |
        Set-Content -Path $rtNote -Encoding UTF8
}

Write-Step "Create zip"
if (Test-Path $ZipPath) {
    Remove-Item $ZipPath -Force
}
Compress-Archive -Path (Join-Path $Staging "*") -DestinationPath $ZipPath -CompressionLevel Optimal

Write-Host ""
Write-Host "Done." -ForegroundColor Green
Write-Host "  Folder: $Staging"
Write-Host "  Zip:    $ZipPath"
Write-Host ""
Write-Host "Run: $(Join-Path $Staging 'MotionFlow.Studio.exe')"