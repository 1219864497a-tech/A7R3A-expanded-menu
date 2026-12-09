@echo off
color 0B
cd /d "%~dp0"
title A7R3A Expanded Menu V1.50 - Unload
echo Unloading the menu module (the .so) ...
echo   Note: the FL4 kernel module cannot be unloaded by design;
echo   it lives in RAM only and disappears after a cold boot
echo   (pull the battery for 10 s). With no LUT selected it is
echo   a pure pass-through, so the camera behaves normally.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -Quit
if errorlevel 1 color 0C
echo.
pause
color 07
