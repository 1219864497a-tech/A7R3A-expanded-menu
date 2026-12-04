@echo off
rem test.cmd - run test.ps1 from anywhere, without worrying about:
rem   * the space in "C:\dsh workspace" (cd needs quotes)
rem   * PowerShell execution policy blocking .ps1
rem
rem Usage (same switches as test.ps1):
rem   test.cmd -Status
rem   test.cmd
rem   test.cmd -So build\addon_all.so -Gates new
rem   test.cmd -Quit
rem   test.cmd -Arm
rem   test.cmd -Restore
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" %*
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" (
  echo.
  echo [exit %RC%]
)
if "%~1"=="" pause
exit /b %RC%
