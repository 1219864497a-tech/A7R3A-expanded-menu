@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

echo ============================================================
echo   A7R3A 拓展菜单  V1.00
echo   纯 RAM 注入 · 低风险 · 未固化（拔电池即完全恢复）
echo ============================================================
echo.

set LOG=%~dp0inject-log.txt
break > "%LOG%"

echo [0/3] 检查 USB 模式 ...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
 "$d = Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like 'USB\VID_054C*' };" ^
 "if (-not $d) { Write-Host '  [X] 没有检测到相机，请开机并插好数据线' -ForegroundColor Red; exit 2 };" ^
 "$pid = ($d | ForEach-Object { if ($_.InstanceId -match 'PID_([0-9A-F]{4})') { $matches[1] } });" ^
 "Write-Host ('  检测到 PID: ' + ($pid -join ','));" ^
 "if ($pid -contains '0D99' -or $pid -contains '0336') { Write-Host '  [OK] USB 模式正确' -ForegroundColor Green; exit 0 };" ^
 "Write-Host '' ;" ^
 "Write-Host '  [X] 相机当前不在「大容量存储」模式。' -ForegroundColor Red;" ^
 "Write-Host '      请在相机上：MENU -> 设置 -> USB连接 -> 大容量存储' -ForegroundColor Yellow;" ^
 "Write-Host '      然后再运行本脚本。' -ForegroundColor Yellow;" ^
 "exit 3"
if errorlevel 3 goto setup
if errorlevel 2 goto notfound

echo.
echo [1/3] 检查驱动状态 ...
powershell -NoProfile -ExecutionPolicy Bypass -File "test.ps1" -Status 2>&1 | Out-File -FilePath "%LOG%" -Encoding utf8

echo.
echo [2/3] 注入模块（约 20 秒）...
powershell -NoProfile -ExecutionPolicy Bypass -File "test.ps1" -So "build\addon_release.so" 2>&1 | Out-File -FilePath "%LOG%" -Encoding utf8 -Append

echo.
echo [3/3] 完成。
echo.
echo   相机上：MENU -^> 第 7 个大类
echo   卸载  ：双击「卸载.cmd」
echo   出问题：拔电池 10 秒即可完全恢复（本方案不写 Flash）
echo   日志  ：%LOG%
echo.
pause
exit /b 0

:setup
echo.
pause
exit /b 1

:notfound
echo.
pause
exit /b 1
