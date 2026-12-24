@echo off
cd /d "%~dp0"
powershell -STA -NoProfile -ExecutionPolicy Bypass -File "%~dp0installer.ps1" -Action Install -GameDir "%~1"
if errorlevel 1 pause
exit /b %ERRORLEVEL%
