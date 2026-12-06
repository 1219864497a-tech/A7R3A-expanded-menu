@echo off
chcp 65001 >nul
rem One-click FL4 STAT capture: pick a look -> half-press + one real shot ->
rem per-pipeline verdict (matrix+coef / preview gamma / photo gamma / 3D grid).
rem
rem   no argument   : look 3, prompts you before/after the shutter work
rem   "7"           : look 7
rem   "--wait 20"   : no prompt, just wait 20 s
rem   "--diag"      : dump raw camera evidence (lsmod / dmesg / STAT) only
rem   "--selftest"  : offline check of the parser (no camera needed)
rem
rem NOTE: this file must stay ASCII-only. cmd.exe parses .cmd in the OEM
rem codepage, so UTF-8 Chinese here gets eaten and turns into bogus commands.
rem Chinese output comes from Python (host\fl4_stat.py).
rem Requires: FL4 kmod already insmod'ed and addon_lut.so already injected,
rem otherwise the script stops with cat=0 or rc=-9.
setlocal
cd /d "%~dp0"

if not exist "host\fl4ctl" (
    echo [*] building camera-side helper ...
    call "host\build_fl4ctl.cmd" || goto fail
)

python "host\fl4_stat.py" %*
set "RC=%ERRORLEVEL%"
echo.
if /i "%FL4_NOPAUSE%"=="1" exit /b %RC%
pause
exit /b %RC%

:fail
echo [!] host\build_fl4ctl.cmd failed
echo.
if /i "%FL4_NOPAUSE%"=="1" exit /b 1
pause
exit /b 1
