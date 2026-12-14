# Dot-source from build/pack scripts so failures print a clear banner before exit.
if ($script:ZMotionBuildFailTrap) { return }
$script:ZMotionBuildFailTrap = $true
$script:ErrorActionPreference = "Stop"

trap {
    Write-Host ""
    Write-Host "========================================" -ForegroundColor Red
    Write-Host " 构建失败" -ForegroundColor Red
    Write-Host "========================================" -ForegroundColor Red
    Write-Host $_.Exception.Message -ForegroundColor Red
    if ($_.ScriptStackTrace) {
        Write-Host $_.ScriptStackTrace -ForegroundColor DarkGray
    }
    $code = 1
    if ($null -ne $LASTEXITCODE -and $LASTEXITCODE -ne 0) { $code = $LASTEXITCODE }
    exit $code
}