@echo off
REM One-click injector. Self-elevates once (same idea as the upstream
REM a7r3-ram-extension-menu launcher): the WHOLE flow - manual Zadig 2.8 bind,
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
title A7R3A Expanded Menu V1.82 (final 5-page menu / touch and mask fix)
echo Starting... (log: inject-log.txt)
echo   driver : manual Zadig 2.8 bind (libusb-win32 1.2.7.3), restore Windows driver when done
echo   note   : when Zadig opens, select Sony 054C:0D99 -> libusb-win32 1.2.7.3 -> Replace Driver, then close it
echo   [1/2] FL4 kernel module  (RAM only, enables the LUT page)
echo   [2/2] menu module .so
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -OneClick
set RC=%errorlevel%
if not "%RC%"=="0" color 0C
echo.
echo ----------------------------------------------------------
if "%RC%"=="0" echo   OK - log gate passed; open MENU on the camera, 7th tab
if "%RC%"=="1" echo   FAILED (1) - safety gate WARN / preflight or status error, see above
if "%RC%"=="2" echo   FAILED (2) - camera not detected OR post-injection log verdict FAIL
if "%RC%"=="3" echo   FAILED (3) - camera USB mode is not Mass Storage
if "%RC%"=="4" echo   FAILED (4) - PnP model is not ILCE-7RM3A
if "%RC%"=="5" echo   FAILED (5) - Python 3.8+ not found. Install it first: winget install Python.Python.3.11
if "%RC%"=="6" echo   FAILED (6) - FL4 module not confirmed 5/5; menu .so was NOT injected
echo   log file: %~dp0inject-log.txt
echo ----------------------------------------------------------
echo.
pause
color 07
