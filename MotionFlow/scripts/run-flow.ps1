param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$FlowPath,

    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug"
)

$Root = Split-Path $PSScriptRoot -Parent
$Runner = Join-Path $Root "src\MotionFlow.Runner\bin\x64\$Configuration\net9.0\win-x64\MotionFlow.Runner.exe"
if (-not (Test-Path $Runner)) {
    $Runner = Join-Path $Root "src\MotionFlow.Runner\bin\$Configuration\net9.0\win-x64\MotionFlow.Runner.exe"
}
if (-not (Test-Path $Runner)) {
    $Runner = Get-ChildItem -Path (Join-Path $Root "src\MotionFlow.Runner\bin") -Filter MotionFlow.Runner.exe -Recurse -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty FullName
}
if (-not (Test-Path $Runner)) {
    Write-Error "请先生成 MotionFlow.Runner: dotnet build `"$Root\src\MotionFlow.Runner\MotionFlow.Runner.csproj`" -c $Configuration -p:Platform=x64"
    exit 1
}

& $Runner $FlowPath
exit $LASTEXITCODE