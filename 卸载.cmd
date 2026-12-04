@echo off
color 0B
cd /d "%~dp0"
title A7R3A Õÿ’π≤Àµ• V1.00  -  –∂‘ÿ
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -Quit
if errorlevel 1 color 0C
echo.
pause
color 07

