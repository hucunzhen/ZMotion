#requires -Version 5.1
param(
    [switch]$Push
)

$Root = Split-Path $PSScriptRoot -Parent
$ver = (Get-Content (Join-Path $Root "VERSION") -Raw).Trim()
$tag = "v$ver"

Set-Location $Root
if (git rev-parse $tag 2>$null) {
    Write-Error "Tag $tag already exists."
    exit 1
}

& (Join-Path $PSScriptRoot "sync-version.ps1")
git add VERSION native/MotionOperatorNative/Version.h
$dirty = git status --porcelain
if ($dirty) {
    Write-Host "Uncommitted version files — commit before tagging." -ForegroundColor Yellow
}

git tag -a $tag -m "MotionFlow $ver"
Write-Host "Created tag $tag"

if ($Push) {
    & (Join-Path $PSScriptRoot "git-push.ps1") -Tags
}