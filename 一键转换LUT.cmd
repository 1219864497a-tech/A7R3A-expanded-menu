@echo off
setlocal EnableExtensions
chcp 65001 >nul
pushd "%~dp0" >nul
if errorlevel 1 (
  echo [X] Cannot enter the script folder.
  pause
  exit /b 5
)
title A7R3A LUT converter

rem Pick a real Python 3.8+; the Microsoft Store "python" stub fails this probe.
set "PYRUN="
where python >nul 2>&1
if errorlevel 1 goto try_py
python -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>&1
if not errorlevel 1 set "PYRUN=python"

:try_py
if defined PYRUN goto run
where py >nul 2>&1
if errorlevel 1 goto no_python
py -3 -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>&1
if not errorlevel 1 set "PYRUN=py -3"
if defined PYRUN goto run

:no_python
echo [X] Python 3.8+ was not found.
echo     Install it first: winget install Python.Python.3.11
echo     Then double-click this file again.
echo     Do not use the Microsoft Store "python" shortcut stub.
popd
pause
exit /b 5

:run
set "PYTHONUTF8=1"
%PYRUN% -u "%~dp0tools\convert_cube_luts.py" %*
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" color 0C
echo.
echo ----------------------------------------------------------
if "%RC%"=="0" echo   [OK] LUT pack is ready. Copy the LUT folder or ZIP to the SD root.
if not "%RC%"=="0" echo   [X] Stopped or failed. Exit code %RC%.
echo ----------------------------------------------------------
echo.
pause
color 07
popd
exit /b %RC%
