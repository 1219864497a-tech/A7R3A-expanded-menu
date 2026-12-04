@echo off
color 0A
cd /d "%~dp0"
title A7R3A 拓展菜单 V1.00  -  纯 RAM 注入 / 低风险 / 未固化
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test.ps1" -OneClick
if errorlevel 1 goto failed
goto done

:failed
color 0C
echo.
echo ============================================================
echo   注入失败 —— 请查看上面的红字提示
echo   常见原因：相机不在「大容量存储」模式 / 不是 A7R3A /
echo             USB 线不支持数据 / 本次开机已注入过（拔电池重试）
echo ============================================================
echo.

:done
echo.
pause
color 07
