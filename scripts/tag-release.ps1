#requires -Version 5.1
<#
.SYNOPSIS
  根据仓库根 VERSION 创建 annotated tag（vX.Y.Z），可选推送到远程。
#>
param(
    [switch]$Push,
    [string]$Remote = "origin",
    [string]$Branch = "main"
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path $PSScriptRoot -Parent
. (Join-Path $RepoRoot "scripts\Get-ZMotionPaths.ps1")

function Invoke-Git([string[]]$GitArgs) {
    & git -c "safe.directory=$RepoRoot" @GitArgs
    if ($LASTEXITCODE -ne 0) { throw "git $($GitArgs -join ' ') failed ($LASTEXITCODE)" }
}

Set-Location $RepoRoot
$ver = Get-ZMotionVersion
$tag = Get-ZMotionTag

$prevEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
$null = & git -c "safe.directory=$RepoRoot" rev-parse --verify --quiet "refs/tags/$tag" 2>$null
$tagExists = ($LASTEXITCODE -eq 0)
$ErrorActionPreference = $prevEap
if ($tagExists) {
    throw "Tag $tag already exists."
}

# 同步 MotionFlow Version.h（若脚本存在）
$sync = Join-Path $script:ZMotionMfRoot "scripts\sync-version.ps1"
if (Test-Path $sync) {
    & $sync
}

Invoke-Git @("tag", "-a", $tag, "-m", "ZMotion $tag")
Write-Host "Created tag $tag" -ForegroundColor Green

if ($Push) {
    Write-Host "Push $Branch + tags -> $Remote ..."
    & git -c "safe.directory=$RepoRoot" -c "http.proxy=" -c "https.proxy=" push $Remote $Branch
    if ($LASTEXITCODE -ne 0) { throw "push $Branch failed" }
    & git -c "safe.directory=$RepoRoot" -c "http.proxy=" -c "https.proxy=" push $Remote $tag
    if ($LASTEXITCODE -ne 0) { throw "push tag $tag failed" }
    Write-Host "Pushed $Branch and $tag" -ForegroundColor Green
}
