@echo off
setlocal EnableExtensions
cd /d "%~dp0"

set CONFIG=Release
if /I "%~1"=="debug" set CONFIG=Debug
if /I "%~1"=="release" set CONFIG=Release

echo [PlatformFoundation] Build + Pack (Inno Setup), Configuration=%CONFIG%
echo.

where dotnet >nul 2>&1
if errorlevel 1 (
  echo ERROR: dotnet not found. Install .NET 9 SDK.
  pause
  exit /b 1
)

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build-and-pack.ps1" -Configuration %CONFIG%
set ERR=%ERRORLEVEL%
if not "%ERR%"=="0" (
  echo.
  echo [PlatformFoundation] 构建失败，退出码 %ERR%
  pause
)
exit /b %ERR%