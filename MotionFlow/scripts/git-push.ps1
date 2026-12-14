#requires -Version 5.1
param(
    [string]$Remote = "origin",
    [string]$Branch = "main",
    [switch]$Tags
)

$Root = Split-Path $PSScriptRoot -Parent
Set-Location $Root

$gitArgs = @("-c", "http.proxy=", "-c", "https.proxy=", "push", $Remote, $Branch)
if ($Tags) { $gitArgs += "--tags" }

& git @gitArgs
exit $LASTEXITCODE