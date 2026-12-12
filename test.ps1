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
#
#   -Build picks the module by name instead of hunting for a file:
#     lut      build\addon_lut.so      full build (LUT + touch + STAPLE)
#     release  build\addon_release.so  device-proven set without LUT
#     core     build\addon_core.so     original 6 modules only
#     v11-lut  prebuilt\addon_lut_v1.1.so  known-good V1.1 LUT build
#   Both -OneClick and the plain path honour it; an explicit -So always wins.

param(
    [string]$So = "",
    [ValidateSet('', 'lut', 'release', 'core', 'all', 'v11-lut')][string]$Build = "",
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

# ---------------------------------------------------------------- 环境检查
# 需要 Python 3.8+（依赖库已随包在 .toolchain\，不需要 pip 安装）。
# 这里只检测并提示，不自动安装任何东西。
function Test-PyExe([string]$exe) {
    if (-not $exe) { return $false }
    if ($exe -notin @("python", "python3") -and -not (Test-Path $exe)) { return $false }
    try {
        $out = & $exe -c "import sys;print(1 if sys.version_info>=(3,8) else 0)" 2>$null
        if ($LASTEXITCODE -ne 0) { return $false }
        return ("$out".Trim() -eq "1")
    } catch { return $false }
}

# 嵌入式 CPython 目录里有 pythonXY._pth 时，解释器**忽略 PYTHONPATH**，
# 于是 "import usb" 直接 ModuleNotFoundError。检测到便携版就把三处依赖路径
# 写进 _pth（幂等；首次改动前留 .bak）。
function Update-EmbeddedPth([string]$exe) {
    if (-not $exe -or $exe -notmatch '\\') { return }
    $dir = Split-Path $exe -Parent
    if (-not (Test-Path -LiteralPath $dir)) { return }
    $pth = @(Get-ChildItem -LiteralPath $dir -Filter 'python*._pth' -File -ErrorAction SilentlyContinue |
             Select-Object -First 1)
    if ($pth.Count -eq 0) { return }
    $file = $pth[0].FullName
    $want = @(
        (Join-Path $root '.toolchain'),
        (Join-Path $root 'host'),
        (Join-Path $root 'host\vendor')
    )
    try {
        $lines = @(Get-Content -LiteralPath $file -Encoding ASCII -ErrorAction Stop)
        $missing = @($want | Where-Object {
            $w = $_; -not ($lines | Where-Object { $_.Trim() -eq $w })
        })
        if ($missing.Count -eq 0) { return }
        Copy-Item -LiteralPath $file -Destination ($file + '.bak') -Force -ErrorAction Stop
        # _pth 是"每行一个路径，最后才是 import site"，所以插在 import site 之前。
        $out = New-Object 'System.Collections.Generic.List[string]'
        $done = $false
        foreach ($l in $lines) {
            if (-not $done -and $l.Trim() -eq 'import site') {
                foreach ($m in $missing) { $out.Add($m) }
                $done = $true
            }
            $out.Add($l)
        }
        if (-not $done) { foreach ($m in $missing) { $out.Add($m) } }
        Set-Content -LiteralPath $file -Value $out -Encoding ASCII -ErrorAction Stop
        Write-Host ("[*] 已写入 " + (Split-Path $file -Leaf) + "：嵌入式版不读 PYTHONPATH，只能改这里") -ForegroundColor DarkGray
    } catch {
        Write-Host ("[!] 无法更新 " + (Split-Path $file -Leaf) + "：" + $_.Exception.Message) -ForegroundColor DarkYellow
        Write-Host "    若之后报 ModuleNotFoundError，请手动把 .toolchain / host / host\vendor 三行加进该文件。" -ForegroundColor DarkYellow
    }
}

# -Build / -So 归一化：显式 -So 优先；其次 -Build；最后是历史默认值。
# 找不到构建产物时按 dist\ 的发布副本回退（build\ 不入库）。
function Resolve-ModulePath([string]$explicitSo, [string]$buildName, [switch]$DefaultLut) {
    if ($explicitSo) {
        if ([System.IO.Path]::IsPathRooted($explicitSo)) { return $explicitSo }
        return (Join-Path $root $explicitSo)
    }
    $name = $buildName
    if (-not $name) { if ($DefaultLut) { $name = 'lut' } else { $name = 'core' } }
    $cands = switch ($name) {
        'lut'     { @('build\addon_lut.so', 'dist\addon_lut.so') }
        'all'     { @('build\addon_all.so', 'dist\addon_lut.so') }
        'release' { @('build\addon_release.so', 'dist\addon_release.so') }
        'core'    { @('build\addon_core.so') }
        'v11-lut' { @('prebuilt\addon_lut_v1.1.so', 'build\addon_lut.so.bak-v11') }
        default   { @('build\addon_lut.so') }
    }
    foreach ($c in $cands) {
        $p = Join-Path $root $c
        if (Test-Path -LiteralPath $p) { return $p }
    }
    return (Join-Path $root $cands[0])
}

function Resolve-Py {
    $cands = @()
    if ($env:A7R3A_PYTHON) { $cands += $env:A7R3A_PYTHON }
    $cands += (Join-Path $root ".runtime\python\python.exe")   # 便携版放这里也能自动识别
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

$py = Resolve-Py
if (-not $py) {
    Write-Host ""
    Write-Host "[X] 缺少运行环境：Python 3.8+（64 位）" -ForegroundColor Red
    Write-Host "    本工具用 Python 与相机通信；依赖库已随包放在 .toolchain\，只缺解释器。" -ForegroundColor Yellow
    Write-Host ""
    Write-Host "    安装方式（任选其一）：" -ForegroundColor Cyan
    Write-Host "      winget install Python.Python.3.11" -ForegroundColor Gray
    Write-Host "      或 https://www.python.org/downloads/windows/" -ForegroundColor Gray
    Write-Host "         （安装时勾选 “Add python.exe to PATH”）" -ForegroundColor Gray
    Write-Host ""
    Write-Host "    装好后重新双击 一键注入.cmd。" -ForegroundColor Cyan
    Write-Host "    详细环境要求见 README.md「注入环境要求」一节。" -ForegroundColor DarkGray
    try { Read-Host "按回车退出" | Out-Null } catch { }
    exit 5
}
Write-Host ("[*] python : " + $py) -ForegroundColor DarkGray
Update-EmbeddedPth $py

# ---------------------------------------------------------------- one-click
# Everything the desktop launcher needs lives here (PowerShell is far more
# reliable than a .cmd with Chinese paths and escaped quotes).
if ($OneClick) {
    try { Start-Transcript -Path (Join-Path $root "inject-log.txt") -Append -Force | Out-Null } catch { }
    Write-Host "=== A7R3A 拓展菜单 V1.71（STAPLE · 实时浮窗 · LUT 200% · .zplook） ===" -ForegroundColor Cyan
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
    # 旧版临时 INF 曾把设备名写成 'Sony ILCE-7RM3 MSC (Temp libusb)'（少了 A）。
    # 机型校验是安全底线，必须保持严格 —— 所以这里不是放宽校验，而是把过期的
    # 临时驱动按正确名字（ILCE-7RM3A）重绑一次，再让下面的门禁照常判断。
    $staleTemp = @($models | Where-Object { $_ -match 'Temp libusb' -and $_ -notmatch 'ILCE-7RM3A' })
    if ($staleTemp.Count -gt 0) {
        $isAdminNow = $false
        try {
            $wid = [Security.Principal.WindowsIdentity]::GetCurrent()
            $isAdminNow = (New-Object Security.Principal.WindowsPrincipal($wid)).IsInRole(
                [Security.Principal.WindowsBuiltInRole]::Administrator)
        } catch { }
        if ($isAdminNow) {
            Write-Host ("[*] 检测到过期的临时驱动名: " + ($staleTemp -join ", ")) -ForegroundColor Yellow
            Write-Host "    按 ILCE-7RM3A 重新绑定（这次会带正确型号名）..." -ForegroundColor Yellow
            & $py "$root\host\win_usb_driver.py" restore | Out-Host
            & $py "$root\host\win_usb_driver.py" install-msc | Out-Host
            Start-Sleep -Seconds 2
            $devs = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
                      Where-Object { $_.InstanceId -like 'USB\VID_054C*' })
            $pids = @($devs | ForEach-Object { if ($_.InstanceId -match 'PID_([0-9A-Fa-f]{4})') { $matches[1].ToUpper() } })
            $models = @($devs | ForEach-Object { $_.FriendlyName } | Where-Object { $_ })
        } else {
            Write-Host "[X] 相机现在挂在旧的临时驱动名下，需要管理员权限才能重绑。" -ForegroundColor Red
            Write-Host "    请用 一键注入.cmd（会自提权）重新运行；或先 .\test.ps1 -Arm" -ForegroundColor Yellow
            try { Read-Host "按回车退出" | Out-Null } catch { }
            exit 4
        }
    }
    Write-Host ("[*] 检测到型号   : " + ($models -join " / "))
    $isA7R3A = $false
    $named = $false
    foreach ($m in $models) {
        if ($m -match 'ILCE') { $named = $true }
        if ($m -match 'ILCE-7RM3A' -or $m -match 'ILCE7RM3A' -or $m -match '7RM3A') { $isA7R3A = $true }
    }
    if (-not $named) {
        # Service mode / temporary driver reports a placeholder name, so the model
        # cannot be read here; the injector verifies it over the protocol.
        Write-Host "[!] PnP 读不到型号（Service Mode 或临时 libusb 驱动）—— 改由注入器在线校验。" -ForegroundColor Yellow
        $isA7R3A = $true
    }
    if (-not $isA7R3A) {
        Write-Host ""
        Write-Host "[X] 型号校验失败：本工具只支持 ILCE-7RM3A（A7R3A）。" -ForegroundColor Red
        Write-Host "    检测到的型号：$($models -join ', ')" -ForegroundColor Red
        # 名字里有 ILCE 却没有 A：要么是过期的临时驱动名，要么真是 A7R3。
        # 注入器的在线校验只要求 "ILCE-7RM3"（A7R3 也过），所以这一道门不能放宽 ——
        # 只能把话说明白，让用户知道下一步是"重绑"而不是"拔电池"。
        if (@($models | Where-Object { $_ -match 'ILCE' }).Count -gt 0) {
            Write-Host "    名字里有 ILCE 但没有机型后缀 A：可能是过期的临时驱动名（少了 A）。" -ForegroundColor Yellow
            Write-Host "    以管理员身份重跑一次（一键注入.cmd），脚本会按 ILCE-7RM3A 重绑驱动。" -ForegroundColor Yellow
            Write-Host "    如果重绑后仍是 ILCE-7RM3，那就是 A7R3 而不是 A7R3A —— 请勿注入。" -ForegroundColor Yellow
        } else {
            Write-Host "    A7R3 / A7M3 / 其它机型请勿注入（偏移完全不同，会异常）。" -ForegroundColor Yellow
        }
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
    # 显式给的 -So / -Kmod / -Gates 一律优先；-Build 用来在各构建之间切换，
    # 这样“换一份 .so 再注入”不需要去覆盖 build\ 里的文件。
    $So = Resolve-ModulePath $So $Build -DefaultLut
    if (-not $Kmod) { $Kmod = Join-Path $root "prebuilt\a7r3_fl4_r3a.ko" }
    if (-not $Gates) { $Gates = "lut" }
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
    $zadig = Join-Path $root "host\win_driver\zadig-2.8.exe"
    Write-Host "`n[*] 手动兜底：用随包的 Zadig 2.8 绑定相机（只需一次；一键注入会自动做）..." -ForegroundColor Yellow
    if (-not (Test-Path $zadig)) {
        Write-Host "[X] 找不到 $zadig" -ForegroundColor Red
        Write-Host "    可从 https://github.com/pbatard/libwdi/releases/download/v1.5.0/zadig-2.8.exe 取" -ForegroundColor Yellow
        return
    }
    Write-Host "    Zadig 里：Options → List All Devices → 选 Sony 相机（VID 054C / PID 0D99）" -ForegroundColor Gray
    Write-Host "              驱动栏选 libusb-win32 (v1.2.7.3) → Replace Driver" -ForegroundColor Gray
    Start-Process -FilePath $zadig -Verb RunAs -Wait 2>$null
    & $py "$root\host\win_usb_driver.py" status
    return
}

if ($Quit) {
    Write-Host "`n[*] unloading module ..." -ForegroundColor Cyan
    # --quit 现在会顺手删掉 addon_live/addon_quit/addon_off 三个标记，
    # 所以卸载完可以直接再 -OneClick，不需要拔电池。
    Invoke-Py @("$root\host\r3a_inject.py", "--quit") | Out-Host
    return
}

# ---------------------------------------------------------------- 2b. one-click driver helpers
# 一键注入的驱动策略（与上游 Kevin 的 SonyDriverGuard 同思路）：
#   自提权 → 本脚本 auto-bind 绑 libusb-win32 1.2.7.3 →
#   注入时把 on_wait_senser 接进 deploy_ram 的等待循环（相机切到 Service Mode
#   0x0336 时补绑）→ 结束/失败都调用 Restore-DriverIfBound 还原原生驱动。
# 想保留驱动（下次注入更快）就在仓库根放一个 keep-driver.txt。
$driverBoundHere = $false
function Restore-DriverIfBound {
    if (-not $driverBoundHere) { return }
    if (Test-Path (Join-Path $root 'keep-driver.txt')) {
        Write-Host "`n[*] keep-driver.txt 存在：保留 libusb 驱动（下次注入更快）。" -ForegroundColor DarkGray
        Write-Host "     要读卡：删除该文件后跑一次 .\test.ps1 -Restore" -ForegroundColor DarkGray
        return
    }
    Write-Host "`n[*] 注入结束：把相机驱动还给 Windows（可立即读卡/看照片）..." -ForegroundColor Yellow
    Invoke-Py @("$root\host\win_usb_driver.py", "restore") | Out-Null
    & $py "$root\host\win_usb_driver.py" status
}

# ---------------------------------------------------------------- 3. inject
if (-not $So) { $So = Resolve-ModulePath $So $Build }
if (-not (Test-Path -LiteralPath $So)) {
    Write-Host ("[X] 找不到模块文件：" + $So) -ForegroundColor Red
    if ($Build) {
        Write-Host ("    -Build " + $Build + " 对应的构建还没生成？先跑 .\build.ps1，或用 -So 指定路径。") -ForegroundColor Yellow
    } else {
        Write-Host "    先跑 .\build.ps1，或用 -So / -Build 指定。" -ForegroundColor Yellow
    }
    throw "module not found: $So"
}

# ---------------------------------------------------------------- 3a. driver bind
# 一键注入自己管驱动：绑 libusb-win32 1.2.7.3 → 注入 → 结束自动还原。
# 一键注入.cmd 已自提权，所以绑/还都在管理员上下文里原地做，不再多弹 UAC。
if ($OneClick) {
    $isAdmin = $false
    try {
        $id = [Security.Principal.WindowsIdentity]::GetCurrent()
        $isAdmin = (New-Object Security.Principal.WindowsPrincipal($id)).IsInRole(
            [Security.Principal.WindowsBuiltInRole]::Administrator)
    } catch { }
    if ($isAdmin) {
        Write-Host "`n[*] 相机驱动：需要时自动绑定 libusb-win32 1.2.7.3（Zadig 2.8 同款）..." -ForegroundColor Yellow
        $bindRc = Invoke-Py @("$root\host\win_usb_driver.py", "auto-bind")
        if ($bindRc -ne 0) {
            Write-Host ""
            Write-Host "[X] 自动绑定驱动失败，注入中止（相机应仍是原生驱动，可直接读卡）。" -ForegroundColor Red
            Write-Host "    首次使用请用随包 Zadig 2.8 手动绑一次，之后就能全自动：" -ForegroundColor Yellow
            Write-Host "    host\win_driver\zadig-2.8.exe → Options → List All Devices → 选 Sony 相机（054C:0D99）" -ForegroundColor Gray
            Write-Host "    → 驱动栏选 libusb-win32 (v1.2.7.3) → Replace Driver" -ForegroundColor Gray
            return
        }
        $driverBoundHere = $true
    } else {
        Write-Host "`n[!] 当前窗口不是管理员：无法自动绑定驱动。" -ForegroundColor Yellow
        Write-Host "    请用 一键注入.cmd（它会自己提权）。" -ForegroundColor Yellow
    }
}

# One injection per boot. The module cannot be dlclose'd, so a second injection
# in the same boot is refused by the module itself and the camera keeps running
# the OLD configuration - which reads as "nothing changed". Ask the camera, not
# a local file: /tmp_bt is RAM, so addon_live disappears exactly on a real boot.
Write-Host "`n[*] checking for a module already live in this boot ..." -ForegroundColor DarkGray
# 这一步只是"提示性检查"，绝不能去驱动 MSC->Service Mode 的切换：相机还在大容量存储
# 模式时那会花 10~30s（认证 + 等 0x0336 + 补绑驱动），而这时本来不可能有 live 模块
# （注入后相机会停在 Service Mode）。所以只在相机已处于 Service Mode 时才真去读。
$svcDev = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
            Where-Object { $_.InstanceId -match 'PID_(0336|02A9)' })
if ($svcDev.Count -eq 0) {
    Write-Host "    camera is still in mass-storage mode - skipped (the injector handles the switch)" -ForegroundColor DarkGray
    $probe = ""
} else {
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $probe = (& $py "$root\host\r3a_inject.py" --status 2>&1 | Out-String)
    $ErrorActionPreference = $prevEap
}
if ($probe -match 'addon_live') {
    if (-not $Force) {
        Write-Host ""
        Write-Host "[STOP] the camera still has a live module (addon_live)." -ForegroundColor Red
        Write-Host "       Soft power-off keeps RAM. Pull the battery 10 s, boot," -ForegroundColor Yellow
        Write-Host "       set USB = Mass Storage, then run again." -ForegroundColor Yellow
        Write-Host "       (if you just ran -Quit: the marker is now removed by --quit," -ForegroundColor DarkGray
        Write-Host "        so re-run this script instead of pulling the battery)" -ForegroundColor DarkGray
        Write-Host "       (Add -Force only if you really power-cycled.)" -ForegroundColor DarkGray
        Restore-DriverIfBound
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
    Write-Host "  2) driver bind failed?  run  .\test.ps1 -Arm   (Zadig 2.8, first time only)" -ForegroundColor Yellow
    Write-Host "  3) to read a previous run's log:        .\test.ps1 -Log" -ForegroundColor Yellow
    Restore-DriverIfBound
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
    Write-Host "  [OK] 第 1 页 = 基础开关；第 2 页 = 音效二级菜单 / LUT 参数二级菜单 / LUT 风格 / 刷新 LUT" -ForegroundColor Green
    Write-Host "  Unload: 卸载.cmd   |   Any trouble: pull the battery for 10 s." -ForegroundColor DarkGray
    try { Stop-Transcript | Out-Null } catch { }
    Restore-DriverIfBound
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





