@echo off
setlocal
chcp 65001 >nul
cd /d "%~dp0"
title A7R3A LUT converter

where python >nul 2>&1
if not errorlevel 1 goto run_python
where py >nul 2>&1
if not errorlevel 1 goto run_py
echo [X] Python 3.8+ was not found.
echo     Install it first: winget install Python.Python.3.11
echo     Then double-click this file again.
pause
exit /b 5

:run_python
set "PYTHONUTF8=1"
python -u "%~dp0tools\convert_cube_luts.py" %*
set "RC=%ERRORLEVEL%"
goto done

:run_py
set "PYTHONUTF8=1"
py -3 -u "%~dp0tools\convert_cube_luts.py" %*
set "RC=%ERRORLEVEL%"

:done
if not "%RC%"=="0" color 0C
echo.
echo ----------------------------------------------------------
if "%RC%"=="0" echo   [OK] LUT pack is ready. Copy the LUT folder or ZIP to the SD root.
if not "%RC%"=="0" echo   [X] Stopped or failed. Exit code %RC%.
echo ----------------------------------------------------------
echo.
pause
color 07
exit /b %RC%
