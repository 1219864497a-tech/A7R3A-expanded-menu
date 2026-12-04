@echo off
color 0A
cd /d "%~dp0"
title A7R3A Expanded Menu V1.00
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -OneClick
if errorlevel 1 goto failed
goto done

:failed
color 0C
echo.
echo ==========================================================
echo   INJECT FAILED - please read the messages above
echo   Common causes:
echo     - camera USB mode is not Mass Storage
echo     - camera is not ILCE-7RM3A
echo     - USB cable does not carry data
echo     - module already injected in this boot (pull the battery)
echo ==========================================================
echo.

:done
echo.
pause
color 07