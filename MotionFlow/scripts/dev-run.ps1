#requires -Version 5.1
# 转发到仓库根统一 dev-run（dist\app）
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [switch]$SkipBuild,
    [switch]$SkipNative,
    [switch]$NoMonitor,
    [switch]$NoViewer,
    [switch]$NoConfigEditor,
    [switch]$NoStudio,
    [switch]$PfOnly,
    [string]$FlowPath = ""
)
$MfRoot = Split-Path $PSScriptRoot -Parent
$RepoRoot = Split-Path $MfRoot -Parent
if ($PfOnly) { $NoStudio = $true }
$argsHash = @{ Configuration = $Configuration }
if ($SkipBuild) { $argsHash.SkipBuild = $true }
if ($NoMonitor) { $argsHash.NoMonitor = $true }
if ($NoViewer) { $argsHash.NoViewer = $true }
if ($NoConfigEditor) { $argsHash.NoConfigEditor = $true }
if ($NoStudio) { $argsHash.NoStudio = $true }
if ($FlowPath) { $argsHash.FlowPath = $FlowPath }
& (Join-Path $RepoRoot "scripts\dev-run.ps1") @argsHash
exit $LASTEXITCODE
