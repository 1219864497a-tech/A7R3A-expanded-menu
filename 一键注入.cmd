@echo off
REM One-click injector. Self-elevates once (same idea as the upstream
REM a7r3-ram-extension-menu launcher): the WHOLE flow - bind libusb-win32,
REM inject, restore - then runs inside a single elevated process.  That is what
REM lets the injector bind the camera's Service Mode node (0x0336) from inside
REM its wait loop, right after the camera re-enumerates from the driver swap.
net session >nul 2>&1
if errorlevel 1 (
    echo [*] Administrator rights are required - requesting UAC elevation...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    if errorlevel 1 (
        echo [!] Elevation failed or was cancelled.
        echo     Right-click this file and choose "Run as administrator".
        pause
        exit /b 1
    )
    exit /b 0
)

color 0A
cd /d "%~dp0"
title A7R3A Expanded Menu V1.80 (playback waveform / 5GHz WiFi / STAPLE)
echo Starting... (log: inject-log.txt)
echo   driver : auto-bind libusb-win32 1.2.7.3, restore Windows driver when done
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
