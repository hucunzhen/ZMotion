#requires -Version 5.1
param(
    [switch]$Major,
    [switch]$Minor,
    [switch]$Patch
)

$Root = Split-Path $PSScriptRoot -Parent
$versionFile = Join-Path $Root "VERSION"
$ver = (Get-Content $versionFile -Raw).Trim()
if ($ver -notmatch '^(\d+)\.(\d+)\.(\d+)$') {
    Write-Error "Invalid VERSION: $ver"
    exit 1
}
$ma, $mi, $pa = [int]$Matches[1], [int]$Matches[2], [int]$Matches[3]

if ($Major) { $ma++; $mi = 0; $pa = 0 }
elseif ($Minor) { $mi++; $pa = 0 }
elseif ($Patch) { $pa++ }
else {
    Write-Host "Usage: bump-version.ps1 -Patch | -Minor | -Major"
    exit 1
}

$newVer = "$ma.$mi.$pa"
Set-Content -Path $versionFile -Value $newVer -Encoding UTF8 -NoNewline
& (Join-Path $PSScriptRoot "sync-version.ps1")
Write-Host "VERSION -> $newVer"
Write-Host "Remember to update CHANGELOG.md before tagging."