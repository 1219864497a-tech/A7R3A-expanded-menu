@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

echo 正在卸载（恢复相机原生状态）...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -Quit
echo.
echo 卸载完成。若相机行为异常，拔电池 10 秒即可完全恢复。
pause
