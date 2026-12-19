#requires -Version 5.1
# Dot-source from other scripts: . (Join-Path $RepoRoot "scripts\Get-ZMotionPaths.ps1")

function Get-ZMotionRepoRoot {
    if ($PSScriptRoot) {
        return (Split-Path $PSScriptRoot -Parent)
    }
    throw "PSScriptRoot unavailable"
}

$script:ZMotionRepoRoot = Get-ZMotionRepoRoot
$script:ZMotionDistRoot = Join-Path $script:ZMotionRepoRoot "dist"
$script:ZMotionAppDir = Join-Path $script:ZMotionDistRoot "app"
$script:ZMotionSetupDir = Join-Path $script:ZMotionDistRoot "setup"
$script:ZMotionPfRoot = Join-Path $script:ZMotionRepoRoot "PlatformFoundation"
$script:ZMotionMfRoot = Join-Path $script:ZMotionRepoRoot "MotionFlow"

function Get-ZMotionVersion {
    $vf = Join-Path $script:ZMotionRepoRoot "VERSION"
    if (-not (Test-Path $vf)) {
        $vf = Join-Path $script:ZMotionMfRoot "VERSION"
    }
    if (-not (Test-Path $vf)) {
        throw "Missing VERSION at repo root"
    }
    $v = (Get-Content $vf -Raw).Trim()
    if ($v -notmatch '^(\d+)\.(\d+)\.(\d+)$') {
        throw "VERSION must be x.y.z, got: $v"
    }
    return $v
}

# Git 发布标签：v + VERSION（如 v0.4.0）；安装包文件名使用此字符串
function Get-ZMotionTag {
    return ("v" + (Get-ZMotionVersion))
}
