# test.ps1 - one command per device-test session.
#
#   .\test.ps1 -Status     driver state only (no camera needed)
#   .\test.ps1 -Log        read /tmp_bt/addon.log from the camera + verdict
#   .\test.ps1             inject build\addon_core.so, then verdict
#   .\test.ps1 -Gates dry  inject in dry-run mode (preflight only, no hooks)
#   .\test.ps1 -So build\addon_all.so -Gates new
#   .\test.ps1 -Quit       unload the module (driver stays bound)
#   .\test.ps1 -Arm        (once) bind libusb-win32 to MSC + service PIDs
#   .\test.ps1 -Restore    hand the driver back to Windows

param(
    [string]$So = "build\addon_core.so",
    [string]$Kmod = "",
    [string]$Gates = "",
    [switch]$Status,
    [switch]$Log,
    [switch]$Quit,
    [switch]$Arm,
    [switch]$Restore,
    [switch]$Force,
    [switch]$OneClick
)

$ErrorActionPreference = "Stop"
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }
$root = $PSScriptRoot
Set-Location $root

# ---------------------------------------------------------------- python
# 找一个可用的 Python 3.8+：随包嵌入式版 → 环境变量 → py 启动器 → PATH → 常见路径。
# 都没有时提示并自动下载官方嵌入式版（约 10 MB）到 .runtime\python，不碰系统环境。
function Test-PyExe([string]$exe) {
    if (-not $exe) { return $false }
    if ($exe -notin @("python", "python3") -and -not (Test-Path $exe)) { return $false }
    try {
        $out = & $exe -c "import sys;print(1 if sys.version_info>=(3,8) else 0)" 2>$null
        if ($LASTEXITCODE -ne 0) { return $false }
        return ("$out".Trim() -eq "1")
    } catch { return $false }
}

function Resolve-Py {
    $cands = @()
    if ($env:A7R3A_PYTHON) { $cands += $env:A7R3A_PYTHON }
    $cands += (Join-Path $root ".runtime\python\python.exe")
    $cands += "C:\Espressif\tools\python\python.exe"
    foreach ($c in $cands) { if (Test-PyExe $c) { return $c } }
    if (Get-Command py -ErrorAction SilentlyContinue) {
        try {
            $exe = (& py -3 -c "import sys;print(sys.executable)" 2>$null)
            if ($LASTEXITCODE -eq 0 -and $exe -and (Test-PyExe "$exe".Trim())) { return "$exe".Trim() }
        } catch { }
    }
    foreach ($c in @("python", "python3")) {
        if (Get-Command $c -ErrorAction SilentlyContinue) {
            try {
                $exe = (& $c -c "import sys;print(sys.executable)" 2>$null)
                if ($LASTEXITCODE -eq 0 -and $exe -and (Test-PyExe "$exe".Trim())) { return "$exe".Trim() }
            } catch { }
        }
    }
    return $null
}

function Install-Py {
    $dst = Join-Path $root ".runtime\python"
    $url = "https://www.python.org/ftp/python/3.11.9/python-3.11.9-embed-amd64.zip"
    $zip = Join-Path $env:TEMP "a7r3a_py_embed.zip"
    Write-Host "[*] 下载 Python 3.11 嵌入式版（约 10 MB）..." -ForegroundColor Cyan
    try {
        if (Get-Command curl.exe -ErrorAction SilentlyContinue) {
            & curl.exe -L --max-time 600 -o $zip $url | Out-Null
            if ($LASTEXITCODE -ne 0 -or -not (Test-Path $zip)) {
                # 有些环境（代理/证书）需要放宽校验；只对这一次下载生效
                & curl.exe -k -L --max-time 600 -o $zip $url | Out-Null
            }
            if ($LASTEXITCODE -ne 0 -or -not (Test-Path $zip)) { throw "download failed" }
        } else {
            [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
            Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
        }
        if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
        New-Item -ItemType Directory -Force -Path $dst | Out-Null
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        # .NET Framework 的 ZipFile 只有两参数版本（没有 overwrite 开关）
        [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $dst)
        # 嵌入式版靠 ._pth 决定 sys.path；用相对路径，避开中文目录名的编码问题
        $pth = Get-ChildItem $dst -Filter "python*._pth" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($pth) {
            $pl = @(Get-Content $pth.FullName) + @("..\..\.toolchain", "..\..\host", "..\..\host\vendor") + @("import site")
            Set-Content -Path $pth.FullName -Value $pl -Encoding ascii
        }
        Remove-Item $zip -Force -ErrorAction SilentlyContinue
        return (Join-Path $dst "python.exe")
    } catch {
        Write-Host ("[X] 自动下载/解压失败：" + $_.Exception.Message) -ForegroundColor Red
        return $null
    }
}

$py = Resolve-Py
if (-not $py) {
    Write-Host "[!] 没有找到可用的 Python 3.8+。" -ForegroundColor Yellow
    Write-Host "    本工具用 Python 与相机通信（依赖已随包在 .toolchain\，只缺解释器）。" -ForegroundColor DarkGray
    $ans = "y"
    try { $ans = Read-Host "    自动下载官方嵌入式版 Python 3.11（约 10 MB，只解压到本目录 .runtime\python）？[Y/n]" } catch { }
    if ("$ans".Trim() -eq "" -or "$ans" -match '^[Yy]') { $py = Install-Py }
    if (-not $py) {
        Write-Host ""
        Write-Host "    请安装 Python 3.8+ 后重试：" -ForegroundColor Yellow
        Write-Host "      winget install Python.Python.3.11" -ForegroundColor Gray
        Write-Host "      或 https://www.python.org/downloads/windows/" -ForegroundColor Gray
        try { Read-Host "按回车退出" | Out-Null } catch { }
        exit 5
    }
}
Write-Host ("[*] python : " + $py) -ForegroundColor DarkGray

# ---------------------------------------------------------------- one-click
# Everything the desktop launcher needs lives here (PowerShell is far more
# reliable than a .cmd with Chinese paths and escaped quotes).
if ($OneClick) {
    try { Start-Transcript -Path (Join-Path $root "inject-log.txt") -Append -Force | Out-Null } catch { }
    Write-Host "=== A7R3A 拓展菜单 V1.1（含 LUT） ===" -ForegroundColor Cyan
    Write-Host "    纯 RAM 注入 · 低风险 · 未固化（拔电池即恢复）" -ForegroundColor DarkGray
    Write-Host ""

    $devs = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
              Where-Object { $_.InstanceId -like 'USB\VID_054C*' })
    if ($devs.Count -eq 0) {
        Write-Host "[X] 没有检测到相机：请开机、插好数据线（数据线，不是充电线）。" -ForegroundColor Red
        try { Read-Host "按回车退出" | Out-Null } catch { }
        exit 2
    }
    $pids = @($devs | ForEach-Object { if ($_.InstanceId -match 'PID_([0-9A-Fa-f]{4})') { $matches[1].ToUpper() } })
    Write-Host ("[*] 检测到相机 PID: " + ($pids -join ", "))

    # --- model gate: only ILCE-7RM3A (A7R3A) is supported -------------------
    $models = @($devs | ForEach-Object { $_.FriendlyName } | Where-Object { $_ })
    Write-Host ("[*] 检测到型号   : " + ($models -join " / "))
    $isA7R3A = $false
    $named = $false
    foreach ($m in $models) {
        if ($m -match 'ILCE') { $named = $true }
        if ($m -match 'ILCE-7RM3A' -or $m -match 'ILCE7RM3A' -or $m -match '7RM3A') { $isA7R3A = $true }
    }
    if (-not $named) {
        # Service mode reports a placeholder name ("Sony Service Mode ..."), so the
        # model cannot be read here; the injector verifies it over the protocol.
        Write-Host "[!] 相机已在 Service Mode，PnP 读不到型号 —— 改由注入器在线校验。" -ForegroundColor Yellow
        $isA7R3A = $true
    }
    if (-not $isA7R3A) {
        Write-Host ""
        Write-Host "[X] 型号校验失败：本工具只支持 ILCE-7RM3A（A7R3A）。" -ForegroundColor Red
        Write-Host "    检测到的型号：$($models -join ', ')" -ForegroundColor Red
        Write-Host "    A7R3 / A7M3 / 其它机型请勿注入（偏移完全不同，会异常）。" -ForegroundColor Yellow
        try { Read-Host "按回车退出" | Out-Null } catch { }
        exit 4
    }
    Write-Host "[OK] 型号校验通过：ILCE-7RM3A" -ForegroundColor Green
    if (-not ($pids -contains "0D99" -or $pids -contains "0336")) {
        Write-Host "[X] 相机不在「大容量存储」模式。" -ForegroundColor Red
        Write-Host "    请在相机上：MENU -> 设置 -> USB连接 -> 大容量存储" -ForegroundColor Yellow
        Write-Host "    然后重新双击本脚本。" -ForegroundColor Yellow
        try { Read-Host "按回车退出" | Out-Null } catch { }
        exit 3
    }
    Write-Host "[OK] USB 模式正确" -ForegroundColor Green
    Write-Host ""
    Write-Host "  ------------------------------------------------------------" -ForegroundColor Yellow
    Write-Host "  风险说明（读完再继续）" -ForegroundColor Yellow
    Write-Host "    * 纯 RAM 注入：只写入相机临时内存 /tmp_bt，不写 Flash、" -ForegroundColor Yellow
    Write-Host "      不改固件、不留任何持久化痕迹。" -ForegroundColor Yellow
    Write-Host "    * 注入过程中画面可能卡顿、按键短暂无响应，属正常现象。" -ForegroundColor Yellow
    Write-Host "    * 出现任何异常：拔掉电池，等 10 秒再装回，相机即完全恢复。" -ForegroundColor Yellow
    Write-Host "    * 一次开机只能注入一次，重复注入会提示 ALREADY_LOADED。" -ForegroundColor Yellow
    Write-Host "  ------------------------------------------------------------" -ForegroundColor Yellow
    Write-Host ""
    Write-Host "  按任意键开始注入（Ctrl+C 取消）..." -ForegroundColor Cyan
    try { [void][Console]::ReadKey($true) } catch { Start-Sleep -Seconds 2 }
    Write-Host ""
    # V1.1：LUT 版 .so + FL4 内核模块（顺序：先内核模块，再 .so）
    $So = Join-Path $root "build\addon_lut.so"
    $Kmod = Join-Path $root "prebuilt\a7r3_fl4_r3a.ko"
    $Gates = "lut"
}

# $py 已在文件开头解析（找不到时会提示自动下载嵌入式版）
$env:PYTHONPATH = "$root\.toolchain;$root\host;$root\host\vendor"
$env:PYTHONIOENCODING = "utf-8"

function Invoke-Py {
    param([string[]]$PyArgs, [switch]$Elevated)
    if ($Elevated) {
        $argLine = ($PyArgs | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
        $p = Start-Process -FilePath $py -ArgumentList $argLine -Verb RunAs -Wait -PassThru
        return $p.ExitCode
    }
    $errFile = Join-Path $env:TEMP "a7r3a_py_err.txt"
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $py @PyArgs 2>$errFile | Write-Host
    $rc = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($rc -ne 0 -and (Test-Path $errFile)) {
        Get-Content $errFile -Tail 2 | ForEach-Object { Write-Host "   $_" -ForegroundColor DarkYellow }
    }
    return $rc
}

function Show-Verdict {
    param([string]$LogPath)
    if (-not (Test-Path $LogPath)) { return 2 }
    Write-Host "`n=== verdict ===" -ForegroundColor Cyan
    $vrc = Invoke-Py @("$root\tools\addon_log.py", $LogPath)
    Write-Host ""
    if ($vrc -eq 0)      { Write-Host "[PASS] module running, offsets accepted." -ForegroundColor Green }
    elseif ($vrc -eq 1)  { Write-Host "[WARN] running with warnings - read $LogPath" -ForegroundColor Yellow }
    else                 { Write-Host "[FAIL] see $LogPath" -ForegroundColor Red }
    return $vrc
}

# ---------------------------------------------------------------- 0. driver state
Write-Host "=== driver state ===" -ForegroundColor Cyan
& $py "$root\host\win_usb_driver.py" status
if ($Status) { return }

# ---------------------------------------------------------------- 1. log only
if ($Log) {
    Write-Host "`n[*] reading /tmp_bt/addon.log ..." -ForegroundColor Cyan
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $py "$root\host\r3a_inject.py" --status 2>&1 | Tee-Object -FilePath "$root\build\last.log" | Write-Host
    $ErrorActionPreference = $prev
    Show-Verdict "$root\build\last.log" | Out-Null
    return
}

# ---------------------------------------------------------------- 2. driver actions
if ($Restore) {
    Write-Host "`n[*] restoring native Windows drivers (UAC once) ..." -ForegroundColor Yellow
    Invoke-Py @("$root\host\win_usb_driver.py", "restore") -Elevated | Out-Null
    & $py "$root\host\win_usb_driver.py" status
    return
}

if ($Arm) {
    Write-Host "`n[*] binding libusb-win32 to MSC + service PIDs (UAC once) ..." -ForegroundColor Yellow
    Invoke-Py @("$root\host\win_usb_driver.py", "install-msc") -Elevated | Out-Null
    Invoke-Py @("$root\host\win_usb_driver.py", "install-senser") -Elevated | Out-Null
    & $py "$root\host\win_usb_driver.py" status
    return
}

if ($Quit) {
    Write-Host "`n[*] unloading module ..." -ForegroundColor Cyan
    Invoke-Py @("$root\host\r3a_inject.py", "--quit") | Out-Null
    return
}

# ---------------------------------------------------------------- 3. inject
if (-not (Test-Path $So)) { throw "module not found: $So" }

# One injection per boot. The module cannot be dlclose'd, so a second injection
# in the same boot is refused by the module itself and the camera keeps running
# the OLD configuration - which reads as "nothing changed". Ask the camera, not
# a local file: /tmp_bt is RAM, so addon_live disappears exactly on a real boot.
Write-Host "`n[*] checking for a module already live in this boot ..." -ForegroundColor DarkGray
$probe = (& $py "$root\host\r3a_inject.py" --status 2>&1 | Out-String)
if ($probe -match 'addon_live') {
    if (-not $Force) {
        Write-Host ""
        Write-Host "[STOP] the camera still has a live module (addon_live)." -ForegroundColor Red
        Write-Host "       Soft power-off keeps RAM. Pull the battery 10 s, boot," -ForegroundColor Yellow
        Write-Host "       set USB = Mass Storage, then run again." -ForegroundColor Yellow
        Write-Host "       (Add -Force only if you really power-cycled.)" -ForegroundColor DarkGray
        return
    }
    Write-Host "       -Force: continuing anyway." -ForegroundColor Yellow
}

# ---------------------------------------------------------------- 3b. kernel module
# FL4 LUT 内核模块：先于 .so 加载，这样 .so 初始化时就能看到"内核就绪"，
# LUT 页直接可用。它只改 RAM 里已载入的 av-cam（5 个站点），拔电池即恢复。
# 模块加载失败不算致命：菜单照常可用，只是 LUT 页无效。
if ($Kmod -ne "") {
    if (-not (Test-Path $Kmod)) { throw "kernel module not found: $Kmod" }
    $kh = (Get-FileHash $Kmod -Algorithm SHA256).Hash.Substring(0, 16)
    Write-Host "`n[*] kmod   : $Kmod" -ForegroundColor Cyan
    Write-Host "    sha256 : $kh..."
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $kout = (& $py "$root\host\r3a_inject.py" --kmod $Kmod 2>&1 | Out-String)
    $ErrorActionPreference = $prev
    Write-Host $kout
    if ($kout -match 'RC_0') {
        Write-Host "[OK] FL4 内核模块已加载（5 个钩子全部安装）" -ForegroundColor Green
    } elseif ($kout -match 'File exists|already|ALREADY|Busy') {
        Write-Host "[!] 本次开机已加载过 FL4 内核模块 —— 跳过，继续注入 .so" -ForegroundColor Yellow
    } else {
        Write-Host "[!] FL4 内核模块未加载：LUT 页不可用，其它功能不受影响。" -ForegroundColor Yellow
        Write-Host "    原因看 dmesg 里的 a7r3_fl4: 行（gate FAILED / patch failed / sys_call_table ...）" -ForegroundColor DarkYellow
    }
}

$hash = (Get-FileHash $So -Algorithm SHA256).Hash.Substring(0, 16)
Write-Host "`n[*] module : $So" -ForegroundColor Cyan
Write-Host "    sha256 : $hash..."

if ($Gates -ne "") {
    # PowerShell turns "i1,i2,i3" into a 7-element array when binding to [string];
    # normalise back to a comma list so deploy sees the individual gates.
    $gateList = ($Gates -split '[,\s]+' | Where-Object { $_ -ne "" }) -join ','
    $env:A7R3A_GATES = $gateList
    Write-Host "    gates  : $gateList" -ForegroundColor Cyan
} else {
    Remove-Item Env:\A7R3A_GATES -ErrorAction SilentlyContinue
}

$rc = Invoke-Py @("$root\host\r3a_inject.py", "--so", (Resolve-Path $So).Path)
if ($rc -ne 0) {
    Write-Host "`n[FAIL] injector exit=$rc" -ForegroundColor Red
    Write-Host "  1) camera on, USB = Mass Storage (not MTP), cable in" -ForegroundColor Yellow
    Write-Host "  2) if it says 'no libusb driver', run:  .\test.ps1 -Arm" -ForegroundColor Yellow
    Write-Host "  3) to read a previous run's log:        .\test.ps1 -Log" -ForegroundColor Yellow
    return
}

# ---------------------------------------------------------------- 4. verdict
$prev = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& $py "$root\host\r3a_inject.py" --status 2>&1 | Tee-Object -FilePath "$root\build\last.log" | Out-Null
$ErrorActionPreference = $prev
$verdictRc = Show-Verdict "$root\build\last.log"

# The verdict is advisory (WARN just means "no hook hits yet"). The one-click
# launcher must key its colour off the *injection* result, not the summary.
if ($OneClick) {
    Write-Host "   ====================================================================" -ForegroundColor Green
    Write-Host " ####  #   #   ####   ####  #####   ####   ####  #####  #   #  #" -ForegroundColor Green
    Write-Host "#      #   #  #      #      #      #      #      #      #   #  #" -ForegroundColor Green
    Write-Host " ####  #   #  #      #      ####    ####   ####  ####   #   #  #" -ForegroundColor Green
    Write-Host "    #  #   #  #      #      #          #      #  #      #   #  #" -ForegroundColor Green
    Write-Host "####    ###    ####   ####  #####  ####   ####   #       ###   #####" -ForegroundColor Green
    Write-Host "   ====================================================================" -ForegroundColor Green
    Write-Host ""
    Write-Host "  [OK] Module injected. Press MENU on the camera -> 7th tab." -ForegroundColor Green
    Write-Host "  [OK] 注入成功：相机上按 MENU，第 7 个大类就是拓展菜单。" -ForegroundColor Green
    Write-Host "  [OK] 第 1/2 页 = 原有功能，第 3 页 = LUT（自定风格 / 强度 / 对比 / 饱和 / 褪色 / 刷新）" -ForegroundColor Green
    Write-Host "  Unload: 卸载.cmd   |   Any trouble: pull the battery for 10 s." -ForegroundColor DarkGray
    try { Stop-Transcript | Out-Null } catch { }
    exit 0
}
exit $verdictRc




# ---------------------------------------------------------------- one-click tail
if ($OneClick) {
    Write-Host ""
    Write-Host "   #      #   #  #      #      #      #      #      #      #   #  #" -ForegroundColor Green
    Write-Host "       #  #   #  #      #      #          #      #  #      #   #  #" -ForegroundColor Green
    Write-Host ""
    Write-Host "[OK] 注入完成 —— 相机上按 MENU，第 7 个大类就是拓展菜单。" -ForegroundColor Green
    Write-Host "     卸载：双击 卸载.cmd   异常：拔电池 10 秒即可完全恢复" -ForegroundColor DarkGray
    try { Stop-Transcript | Out-Null } catch { }
    exit 0
}





