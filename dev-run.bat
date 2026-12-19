@echo off
REM 统一目录 dist\app：编译 PF+MF 并启动（免安装包）
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\dev-run.ps1" %*
exit /b %ERRORLEVEL%
