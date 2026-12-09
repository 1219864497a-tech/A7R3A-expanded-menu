@echo off
color 0A
cd /d "%~dp0"
title A7R3A Expanded Menu V1.50 (live LUT panel / 200% / .zplook)
echo Starting... (log: inject-log.txt)
echo   [1/2] FL4 kernel module  (RAM only, enables the LUT page)
echo   [2/2] menu module .so
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -OneClick
set RC=%errorlevel%
if not "%RC%"=="0" color 0C
echo.
echo ----------------------------------------------------------
if "%RC%"=="0" echo   OK - open MENU on the camera, 7th tab (page 2 = sub-menus + LUT)
if "%RC%"=="1" echo   FAILED (1) - injection error, see messages above
if "%RC%"=="2" echo   FAILED (2) - camera not detected
if "%RC%"=="3" echo   FAILED (3) - camera USB mode is not Mass Storage
if "%RC%"=="4" echo   FAILED (4) - camera model is not ILCE-7RM3A
if "%RC%"=="5" echo   FAILED (5) - Python 3.8+ not found. Install it first: winget install Python.Python.3.11
echo   log file: %~dp0inject-log.txt
echo ----------------------------------------------------------
echo.
pause
color 07
