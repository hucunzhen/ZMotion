#requires -Version 5.1
# 转发到仓库根统一 dev-run（dist\app）；默认不启 Studio，除非 -WithStudio
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [switch]$SkipBuild,
    [switch]$NoMonitor,
    [switch]$NoViewer,
    [switch]$NoConfigEditor,
    [switch]$WithStudio,
    [string]$FlowPath = ""
)
$PfRoot = Split-Path $PSScriptRoot -Parent
$RepoRoot = Split-Path $PfRoot -Parent
$argsHash = @{ Configuration = $Configuration }
if ($SkipBuild) { $argsHash.SkipBuild = $true }
if ($NoMonitor) { $argsHash.NoMonitor = $true }
if ($NoViewer) { $argsHash.NoViewer = $true }
if ($NoConfigEditor) { $argsHash.NoConfigEditor = $true }
if (-not $WithStudio) { $argsHash.NoStudio = $true }
if ($FlowPath) { $argsHash.FlowPath = $FlowPath }
& (Join-Path $RepoRoot "scripts\dev-run.ps1") @argsHash
exit $LASTEXITCODE
