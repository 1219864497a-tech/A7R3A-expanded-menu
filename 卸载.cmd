@echo off
color 0B
cd /d "%~dp0"
title A7R3A Expanded Menu V1.80 - Unload
echo Unloading the menu module (the .so) ...
echo   Note: the FL4 kernel module cannot be unloaded by design;
echo   it lives in RAM only and disappears after a cold boot
echo   (pull the battery for 10 s). Only an acknowledged teardown clears
echo   addon_live; an unconfirmed unload keeps the marker and refuses re-injection.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -Quit
if errorlevel 1 color 0C
echo.
pause
color 07
