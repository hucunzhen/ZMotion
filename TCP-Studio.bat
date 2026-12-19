@echo off
setlocal
chcp 65001 >nul
python -X utf8 "%~dp0MotionFlow\tests\MotionFlow.Tests\launch.py" studio
set "rc=%errorlevel%"
if "%rc%"=="20" exit /b 0
if "%rc%"=="0" exit /b 0
if not defined ZMOTION_BATCH_NO_PAUSE pause
exit /b %rc%
