@echo off
cd /d "%~dp0"
powershell -STA -NoProfile -ExecutionPolicy Bypass -File "%~dp0installer.ps1" -Action Uninstall -GameDir "%~1"
if errorlevel 1 pause
exit /b %ERRORLEVEL%
