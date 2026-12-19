@echo off
REM 仅杀旧进程并启动已编译输出（不重新编译）
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\dev-run.ps1" -SkipBuild %*
exit /b %ERRORLEVEL%
