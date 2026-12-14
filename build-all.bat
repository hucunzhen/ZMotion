@echo off
setlocal EnableExtensions
cd /d "%~dp0"

set CONFIG=Release
if /I "%~1"=="debug" set CONFIG=Debug
if /I "%~1"=="release" set CONFIG=Release

echo [ZMotion] Build All: PlatformFoundation + MotionFlow  (%CONFIG%)
echo.

where dotnet >nul 2>&1
if errorlevel 1 (
  echo ERROR: 未找到 dotnet，请安装 .NET 9 SDK。
  pause
  exit /b 1
)

set PS_ARGS=-Configuration %CONFIG%
if /I "%~2"=="portable" set PS_ARGS=%PS_ARGS% -PortableOnly
if /I "%~2"=="pf-only" set PS_ARGS=%PS_ARGS% -SkipMotionFlow
if /I "%~2"=="mf-only" set PS_ARGS=%PS_ARGS% -SkipPlatformFoundation

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build-all.ps1" %PS_ARGS%
set ERR=%ERRORLEVEL%
if not "%ERR%"=="0" (
  echo.
  echo 构建失败，退出码 %ERR%
  pause
)
exit /b %ERR%