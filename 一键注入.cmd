@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

echo ============================================================
echo   A7R3A 拓展菜单 - 一键注入（纯 RAM，不写 Flash）
echo ============================================================
echo.

echo [1/3] 检查相机连接与驱动状态 ...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -Status
if errorlevel 1 goto fail

echo.
echo [2/3] 注入模块（约 20 秒）...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -So "%~dp0build\addon_release.so"
if errorlevel 1 goto fail

echo.
echo [3/3] 完成。
echo.
echo   相机上：MENU -^> 第 7 个大类
echo   卸载  ：双击「卸载.cmd」或运行 test.ps1 -Quit
echo   出问题：拔电池 10 秒即可完全恢复（本方案不写 Flash）
echo.
pause
exit /b 0

:fail
echo.
echo [失败] 请检查：
echo   1. 相机已开机，MENU -^> 设置 -^> USB连接 -^> 大容量存储
echo   2. USB 线是数据线，直连电脑（不要用 Hub）
echo   3. 若提示 ALREADY_LOADED：拔电池 10 秒后重试
echo.
pause
exit /b 1
