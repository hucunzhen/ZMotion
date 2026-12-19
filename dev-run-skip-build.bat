@echo off
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\dev-run.ps1" -SkipBuild %*
exit /b %ERRORLEVEL%
