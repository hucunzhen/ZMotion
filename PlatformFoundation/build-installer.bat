@echo off
setlocal
cd /d "%~dp0"

set CONFIG=Release
if /I "%~1"=="debug" set CONFIG=Debug
if /I "%~1"=="release" set CONFIG=Release

echo [PlatformFoundation] Inno installer, self-contained, %CONFIG%
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build-installer.ps1" -Configuration %CONFIG%
set ERR=%ERRORLEVEL%
if not "%ERR%"=="0" (
  echo.
  echo [PlatformFoundation] 构建失败，退出码 %ERR%
  pause
)
exit /b %ERR%