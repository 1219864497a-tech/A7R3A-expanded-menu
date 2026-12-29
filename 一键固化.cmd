@echo off
REM A7R3A high-risk one-click persistent installer (/etc).  Self-elevates once.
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

chcp 65001 >nul
cd /d "%~dp0"
title A7R3A one-click persistence
echo WARNING: this flow writes camera /etc (persistent loader) and SD card.
echo A failed or interrupted write can prevent the camera from booting or lose warranty.
echo Read docs\ONE-CLICK-PERSIST.md first; do not continue if you do not accept the risk.
echo.
echo Starting A7R3A one-click persistence...
echo (all Chinese prompts and progress are printed by the Python helper below)
echo.

where python >nul 2>&1
if not errorlevel 1 goto run_python
where py >nul 2>&1
if not errorlevel 1 goto run_py
echo [X] Python 3.8+ was not found. Install it first:
echo     winget install Python.Python.3.11
echo     then double-click this file again.
pause
exit /b 5

:run_python
python -u "%~dp0host\oneclick_persist_a7r3a.py" %*
set RC=%errorlevel%
goto done

:run_py
py -3 -u "%~dp0host\oneclick_persist_a7r3a.py" %*
set RC=%errorlevel%

:done
if not "%RC%"=="0" color 0C
echo.
echo ----------------------------------------------------------
if "%RC%"=="0" echo   [OK] Finished. Read the next-step instructions above.
if not "%RC%"=="0" echo   [X] Stopped or failed (exit %RC%). Read the red message above.
echo ----------------------------------------------------------
echo.
pause
color 07
exit /b %RC%
