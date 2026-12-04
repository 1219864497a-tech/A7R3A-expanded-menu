@echo off
color 0B
cd /d "%~dp0"
title A7R3A Expanded Menu V1.00 - Unload
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -Quit
if errorlevel 1 color 0C
echo.
pause
color 07