@echo off
cd /d "%~dp0.."
call "%~dp0..\dev-run.bat" %*
exit /b %ERRORLEVEL%
