# test.ps1 - one command per device-test session.
#
#   .\test.ps1 -Status     driver state only (no camera needed)
#   .\test.ps1 -Log        read /tmp_bt/addon.log from the camera + verdict
#   .\test.ps1             inject build\addon_core.so, then verdict
#   .\test.ps1 -Gates dry  inject in dry-run mode (preflight only, no hooks)
#   .\test.ps1 -So build\addon_all.so -Gates new
#   .\test.ps1 -Quit       unload the module (driver stays bound)
#   .\test.ps1 -Arm        manual fallback: open bundled Zadig 2.8 to bind libusb-win32
#   .\test.ps1 -Restore    hand the driver back to Windows
#
#   -Build picks the module by name instead of hunting for a file:
#     lut      prebuilt\oneclick-a7r3a-20261226\addon_lut.so  (latest release; dev build fallback)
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
# 'lut' 默认优先当前发布包（prebuilt\oneclick-a7r3a-20261226），再回退 build 开发产物和 dist 旧副本。
function Resolve-ModulePath([string]$explicitSo, [string]$buildName, [switch]$DefaultLut) {
    if ($explicitSo) {
        if ([System.IO.Path]::IsPathRooted($explicitSo)) { return $explicitSo }
        return (Join-Path $root $explicitSo)
    }
    $name = $buildName
    if (-not $name) { if ($DefaultLut) { $name = 'lut' } else { $name = 'core' } }
    $cands = switch ($name) {
        'lut'     { @('prebuilt\oneclick-a7r3a-20261226\addon_lut.so', 'build\addon_lut.so', 'dist\addon_lut.so') }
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

# ---------------------------------------------------------------- host helpers
$env:PYTHONPATH = "$root\.toolchain;$root\host;$root\host\vendor"
$env:PYTHONIOENCODING = "utf-8"
$lastLog = Join-Path $root "build\last.log"

# 一键注入的驱动策略：绑 libusb-win32 1.2.7.3 → 注入 → 结束/失败都还原原生驱动。
# 想保留驱动（下次注入更快）就在仓库根放一个 keep-driver.txt。
# 标记必须写在脚本作用域：函数里的普通赋值只会改局部副本，导致 finally 重复还原。
$script:driverBoundHere = $false
$script:driverRestoreRc = 0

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

# 只读采集相机状态（stdout+stderr），由调用方写成 UTF-8 日志再做 verdict。
# PS 5.1 的 Tee-Object 默认写 UTF-16LE，addon_log.py 按 UTF-8 读会把 PASS 误判成 WARN。
function Get-StatusDump {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $text = (& $py "$root\host\r3a_inject.py" --status 2>&1 | Out-String)
        $rc = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $prev
    }
    return [pscustomobject]@{ Text = [string]$text; ExitCode = $rc }
}

function Save-StatusLog([string]$Text) {
    $dir = Split-Path -Parent $lastLog
    if (-not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($lastLog, $Text, $utf8)
}

function Restore-DriverIfBound {
    if (-not $script:driverBoundHere) { return }
    if ((Test-Path (Join-Path $root 'keep-driver.txt')) -and (-not $OneClick)) {
        Write-Host "`n[*] keep-driver.txt 存在：保留 libusb 驱动（下次注入更快）。" -ForegroundColor DarkGray
        Write-Host "     要读卡：删除该文件后跑一次 .\test.ps1 -Restore" -ForegroundColor DarkGray
        $script:driverBoundHere = $false
        return
    }
    Write-Host "`n[*] 注入结束：把相机驱动还给 Windows（可立即读卡/看照片）..." -ForegroundColor Yellow
    $restoreRc = Invoke-Py @("$root\host\win_usb_driver.py", "restore")
    if ($restoreRc -eq 0) {
        $script:driverBoundHere = $false
        $script:driverRestoreRc = 0
    } else {
        $script:driverRestoreRc = $restoreRc
        Write-Host "[X] 驱动还原未完成（exit=$restoreRc）；保留驱动所有权记录，请修复后重跑 .\test.ps1 -Restore。" -ForegroundColor Red
    }
    & $py "$root\host\win_usb_driver.py" status
}

try {

# ---------------------------------------------------------------- one-click
# Everything the desktop launcher needs lives here (PowerShell is far more
# reliable than a .cmd with Chinese paths and escaped quotes).
if ($OneClick) {
    try { Start-Transcript -Path (Join-Path $root "inject-log.txt") -Append -Force | Out-Null } catch { }
    Write-Host "=== A7R3A 拓展菜单 V1.82（精简 5 页 · B门选项 · 触摸/遮罩修复） ===" -ForegroundColor Cyan
    Write-Host "    相机侧纯 RAM 注入（Windows 驱动临时切换并还原）" -ForegroundColor DarkGray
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
            # The rebind below changes the driver store/binding.  Arm the
            # finally-cleanup before the first mutating call, so later model/PID
            # gates that exit early still restore the native driver.
            $script:driverBoundHere = $true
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
    $looksLikeA7R3A = $false
    $named = $false
    foreach ($m in $models) {
        if ($m -match 'ILCE') { $named = $true }
        if ($m -match '(?<![A-Z0-9])ILCE[-_]?7RM3A(?![A-Z0-9])') { $looksLikeA7R3A = $true }
    }
    if ($named -and -not $looksLikeA7R3A) {
        Write-Host ""
        Write-Host "[X] PnP 型号明显不是 ILCE-7RM3A：本工具只支持 A7R3A。" -ForegroundColor Red
        Write-Host "    检测到的型号：$($models -join ', ')" -ForegroundColor Red
        Write-Host "    如果重绑后仍是 ILCE-7RM3，那就是 A7R3 而不是 A7R3A —— 请勿注入。" -ForegroundColor Yellow
        try { Read-Host "按回车退出" | Out-Null } catch { }
        exit 4
    }
    if ($named) {
        Write-Host "[*] PnP 名称是 A7R3A 候选；最终身份以相机 CameraInfo 在线校验为准。" -ForegroundColor Yellow
    } else {
        Write-Host "[!] PnP 读不到可信型号；绑定驱动后将由相机 CameraInfo 在线校验，读不到即中止。" -ForegroundColor Yellow
    }
    if (-not ($pids -contains "0D99" -or ($Force -and $pids -contains "0336"))) {
        Write-Host "[X] 相机不在「大容量存储」模式。" -ForegroundColor Red
        Write-Host "    请在相机上：MENU -> 设置 -> USB连接 -> 大容量存储" -ForegroundColor Yellow
        Write-Host "    然后重新双击本脚本。若相机已在 Service Mode，只有已独立确认机型/固件时才可加 -Force。" -ForegroundColor Yellow
        try { Read-Host "按回车退出" | Out-Null } catch { }
        exit 3
    }
    Write-Host "[OK] USB 模式正确" -ForegroundColor Green
    Write-Host ""
    Write-Host "  ------------------------------------------------------------" -ForegroundColor Yellow
    Write-Host "  风险说明（读完再继续）" -ForegroundColor Yellow
    Write-Host "    * 相机侧纯 RAM 注入：只写入 /tmp_bt 与运行中内存，不写相机 Flash。" -ForegroundColor Yellow
    Write-Host "      Windows 会先打开 Zadig 手动绑定 libusb-win32，注入结束时还原原生 USBSTOR 驱动；" -ForegroundColor Yellow
    Write-Host "      中途强杀可能残留驱动（脚本会按注入前固定的干净基线清理）。" -ForegroundColor Yellow
    Write-Host "      驱动没还原时运行 .\test.ps1 -Restore；拔电池只清相机侧 RAM，不会还原 Windows 驱动。" -ForegroundColor Yellow
    Write-Host "    * 注入过程中画面可能卡顿、按键短暂无响应，属正常现象。" -ForegroundColor Yellow
    Write-Host "    * 相机出现异常：拔掉电池，等 10 秒再装回，相机侧即恢复；Windows 驱动未还原则运行 -Restore。" -ForegroundColor Yellow
    Write-Host "    * 同一次开机只保留一个菜单模块实例。重注前先运行「卸载.cmd」并确认成功，否则会提示 ALREADY_LOADED。" -ForegroundColor Yellow
    Write-Host "      FL4 内核模块没有卸载路径，更新 .ko 仍必须拔电池冷启动。" -ForegroundColor Yellow
    Write-Host "  ------------------------------------------------------------" -ForegroundColor Yellow
    Write-Host ""
    Write-Host "  按任意键开始注入（Ctrl+C 取消）..." -ForegroundColor Cyan
    try { [void][Console]::ReadKey($true) } catch { Start-Sleep -Seconds 2 }
    Write-Host ""
    # V1.1：LUT 版 .so + FL4 内核模块（顺序：先内核模块，再 .so）
    # 显式给的 -So / -Kmod / -Gates 一律优先；-Build 用来在各构建之间切换，
    # 这样“换一份 .so 再注入”不需要去覆盖 build\ 里的文件。
    $So = Resolve-ModulePath $So $Build -DefaultLut
    if (-not $Kmod) { $Kmod = Join-Path $root "prebuilt\oneclick-a7r3a-20261226\a7r3_fl4_r3a.ko" }
    if (-not $Gates) { $Gates = "lut" }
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
$statusRc = $LASTEXITCODE
if ($Status) { exit $statusRc }

# ---------------------------------------------------------------- 1. log only
if ($Log) {
    Write-Host "`n[*] reading /tmp_bt/addon.log ..." -ForegroundColor Cyan
    $dump = Get-StatusDump
    Save-StatusLog $dump.Text
    Write-Host $dump.Text
    $logRc = Show-Verdict $lastLog
    if ($dump.ExitCode -ne 0) {
        Write-Host "[X] 读取相机状态失败（exit=$($dump.ExitCode)）；本次日志判定不可信。" -ForegroundColor Red
        if ($logRc -eq 0) { $logRc = 1 }
    }
    exit $logRc
}

# ---------------------------------------------------------------- 2. driver actions
if ($Restore) {
    Write-Host "`n[*] restoring native Windows drivers (UAC once) ..." -ForegroundColor Yellow
    $restoreRc = Invoke-Py @("$root\host\win_usb_driver.py", "restore") -Elevated
    & $py "$root\host\win_usb_driver.py" status
    exit $restoreRc
}

if ($Arm) {
    $zadig = Join-Path $root "host\win_driver\zadig-2.8.exe"
    Write-Host "`n[*] 手动兜底：用随包的 Zadig 2.8 绑定相机（一键注入也会先打开 Zadig 引导绑定）..." -ForegroundColor Yellow
    if (-not (Test-Path $zadig)) {
        Write-Host "[X] 找不到 $zadig" -ForegroundColor Red
        Write-Host "    可从 https://github.com/pbatard/libwdi/releases/download/v1.5.0/zadig-2.8.exe 取" -ForegroundColor Yellow
        exit 1
    }
    Write-Host "    Zadig 里：Options → List All Devices → 选 Sony 相机（VID 054C / PID 0D99）" -ForegroundColor Gray
    Write-Host "              驱动栏选 libusb-win32 (v1.2.7.3) → Replace Driver" -ForegroundColor Gray
    Start-Process -FilePath $zadig -Verb RunAs -Wait 2>$null
    & $py "$root\host\win_usb_driver.py" status
    $armRc = $LASTEXITCODE
    exit $armRc
}

if ($Quit) {
    Write-Host "`n[*] unloading module ..." -ForegroundColor Cyan
    # --quit 收到模块的逐项撤销确认后才清理控制标记；未确认会返回非零并保留 addon_live。
    $quitRc = Invoke-Py @("$root\host\r3a_inject.py", "--quit")
    if ($quitRc -ne 0) {
        Write-Host "[X] 模块没有确认完成撤销（exit=$quitRc）；不要重新注入，请冷启动相机。" -ForegroundColor Red
        exit $quitRc
    }
    exit 0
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
if ($Kmod -ne "" -and -not (Test-Path -LiteralPath $Kmod)) {
    throw "kernel module not found: $Kmod（尚未改动驱动）"
}

# ---------------------------------------------------------------- 3a. driver bind (manual Zadig)
# 一键注入顺序（2026-12-31 起）：固定干净驱动基线 → 调用随包 Zadig 2.8 手动绑定
# libusb-win32 1.2.7.3 → 校验绑定可用 → 注入 → 结束自动还原原生 USBSTOR。
# 本机 pnputil 自动安装会因驱动签名证书不受信任失败（0x800B0109），
# 所以不再尝试 auto-bind；Zadig 的绑定包会因“基线之后新增”而被还原流程清理。
if ($OneClick) {
    $isAdmin = $false
    try {
        $id = [Security.Principal.WindowsIdentity]::GetCurrent()
        $isAdmin = (New-Object Security.Principal.WindowsPrincipal($id)).IsInRole(
            [Security.Principal.WindowsBuiltInRole]::Administrator)
    } catch { }
    if (-not $isAdmin) {
        Write-Host "`n[X] 当前窗口不是管理员：无法启动 Zadig 绑定驱动，也无法在结束时还原驱动。" -ForegroundColor Red
        Write-Host "    请用 一键注入.cmd（会自提权），或以管理员身份运行 PowerShell 后再试。" -ForegroundColor Yellow
        exit 4
    }

    $zadig = Join-Path $root "host\win_driver\zadig-2.8.exe"
    if (-not (Test-Path -LiteralPath $zadig)) {
        Write-Host "`n[X] 找不到随包的 Zadig 2.8：$zadig" -ForegroundColor Red
        Write-Host "    可从 https://github.com/pbatard/libwdi/releases/download/v1.5.0/zadig-2.8.exe 取" -ForegroundColor Yellow
        exit 1
    }
    if (Test-Path -LiteralPath (Join-Path $root 'keep-driver.txt')) {
        Write-Host "`n[!] 检测到 keep-driver.txt：新的手动 Zadig 一键流程每次都会还原原生驱动，该文件本次不生效。" -ForegroundColor Yellow
    }

    Write-Host "`n[*] 驱动步骤 1/3：固定当前干净驱动基线..." -ForegroundColor Yellow
    $pinRc = Invoke-Py @("$root\host\win_usb_driver.py", "pin-baseline")
    if ($pinRc -ne 0) {
        Write-Host "[X] 无法固定驱动基线（需要相机处于原生 USBSTOR 大容量存储状态且无 Sony libusb 驱动包）。" -ForegroundColor Red
        Write-Host "    请先运行 .\test.ps1 -Restore 恢复原生驱动，再重新运行一键注入。" -ForegroundColor Yellow
        exit 1
    }
    # Pin succeeded.  Any driver package installed from now on is ours; the
    # finally block restores native USBSTOR even if injection fails.
    $script:driverBoundHere = $true

    Write-Host "`n[*] 驱动步骤 2/3：打开随包 Zadig 2.8，请手动绑定 libusb-win32 1.2.7.3 ..." -ForegroundColor Yellow
    Write-Host "    1) Options -> 勾选 List All Devices" -ForegroundColor Gray
    Write-Host "    2) 下拉选 Sony 相机（VID 054C / PID 0D99，显示 ILCE-7RM3A）" -ForegroundColor Gray
    Write-Host "    3) 驱动栏选 libusb-win32 (v1.2.7.3) -> Replace Driver" -ForegroundColor Gray
    Write-Host "    4) 绑定完成后关闭 Zadig，脚本会自动继续注入" -ForegroundColor Gray
    Start-Process -FilePath $zadig -Wait

    Write-Host "`n[*] 驱动步骤 3/3：校验手动绑定是否可用（只读）..." -ForegroundColor Yellow
    $checkRc = Invoke-Py @("$root\host\win_usb_driver.py", "check-binding")
    if ($checkRc -ne 0) {
        Write-Host "[X] 未检测到可用的 libusb-win32 绑定，注入中止；脚本会尝试还原驱动改动。" -ForegroundColor Red
        Write-Host "    请确认 Zadig 里选的是 Sony 相机 054C:0D99 与 libusb-win32 (v1.2.7.3)，必要时重试或先跑 .\test.ps1 -Restore。" -ForegroundColor Yellow
        exit 1
    }
    Write-Host "[OK] 手动绑定已就绪；继续注入，结束时自动还原 Windows 原生 USBSTOR 驱动。" -ForegroundColor Green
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
        exit 1
    }
    Write-Host "       -Force: continuing anyway." -ForegroundColor Yellow
}

# ---------------------------------------------------------------- 3b. kernel module
# FL4 LUT 内核模块：先于 .so 加载，这样 .so 初始化时就能看到"内核就绪"，
# LUT 页直接可用。它只改 RAM 里已载入的 av-cam（5 个站点），拔电池即恢复。
# 内核模块必须明确报告 installed 5/5 hooks；部分安装/加载失败会中止 .so 注入。
$modelVerifiedInSession = $false
if ($Kmod -ne "") {
    $kh = (Get-FileHash $Kmod -Algorithm SHA256).Hash.Substring(0, 16)
    Write-Host "`n[*] kmod   : $Kmod" -ForegroundColor Cyan
    Write-Host "    sha256 : $kh..."
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $kmodArgs = @("$root\host\r3a_inject.py", "--kmod", $Kmod)
    if ($Force) { $kmodArgs += "--force" }
    $kout = (& $py @kmodArgs 2>&1 | Out-String)
    $kmodRc = $LASTEXITCODE
    $ErrorActionPreference = $prev
    Write-Host $kout
    if ($kout -match '\[OK\].*ILCE-7RM3A') {
        # The kmod step validated the body through CameraInfo while it was
        # still a Mass-Storage device.  The next process sees it as a Senser
        # node (no identity query), so carry this one-session proof forward.
        $modelVerifiedInSession = $true
    }
    if ($kmodRc -eq 0 -and $kout -match '(?m)^FL4_READY_5_OF_5\s*$') {
        Write-Host "[OK] FL4 内核模块确认 installed 5/5 hooks。" -ForegroundColor Green
    } elseif ($kmodRc -eq 5 -and $kout -match 'File exists|already loaded|already exists|already inserted|module is already') {
        Write-Host "[!] 本次开机已有 FL4 内核模块；insmod 未执行。无法从该输出重新证明其完整性，继续使用现有模块。" -ForegroundColor Yellow
        Write-Host "    若此前出现过部分安装/异常，请拔电池冷启动后再注入；本次不会声称 5/5。" -ForegroundColor Yellow
    } elseif ($kmodRc -eq 0) {
        Write-Host "[X] kmod 步骤返回 0，但没有独立的 FL4_READY_5_OF_5 准入标记；拒绝继续注入 .so。" -ForegroundColor Red
        exit 6
    } else {
        Write-Host "[X] FL4 内核模块未通过 5/5 准入检查（rc=$kmodRc）；不再继续注入 .so（避免半初始化状态）。" -ForegroundColor Red
        Write-Host "    原因看上面 dmesg 中的 a7r3_fl4: 行（gate FAILED / patch failed / sys_call_table ...）。" -ForegroundColor Yellow
        exit 6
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

$injectArgs = @("$root\host\r3a_inject.py", "--so", (Resolve-Path $So).Path)
if ($modelVerifiedInSession) {
    $injectArgs += "--model-verified"
    Write-Host "[*] 使用本会话前一步 CameraInfo 通过的机型校验结果（Service Mode 无 CameraInfo）。" -ForegroundColor DarkGray
}
if ($Force) { $injectArgs += "--force" }
$rc = Invoke-Py $injectArgs
if ($rc -ne 0) {
    Write-Host "`n[FAIL] injector exit=$rc" -ForegroundColor Red
    Write-Host "  1) camera on, USB = Mass Storage (not MTP), cable in" -ForegroundColor Yellow
    Write-Host "  2) driver bind failed?  run  .\test.ps1 -Arm   (re-open bundled Zadig 2.8 and rebind)" -ForegroundColor Yellow
    Write-Host "  3) to read a previous run's log:        .\test.ps1 -Log" -ForegroundColor Yellow
    exit $rc
}

# ---------------------------------------------------------------- 4. verdict
# Installation runs asynchronously in the camera worker.  Poll for its
# terminal marker (or terminal failure) instead of grading one early snapshot.
$verdictTimeoutSec = 60
if ($env:A7R3A_VERDICT_TIMEOUT_SEC -match '^\d+$') {
    $verdictTimeoutSec = [Math]::Max(5, [Math]::Min(300, [int]$env:A7R3A_VERDICT_TIMEOUT_SEC))
}
$verdictTimedOut = $false
$verdictDeadline = (Get-Date).AddSeconds($verdictTimeoutSec)
while ($true) {
    $dump = Get-StatusDump
    if ($dump.ExitCode -ne 0) { break }
    if ($dump.Text -match 'SDK_INSTALL_COMPLETE|SDK_INIT_ABORT|SDK_PREFLIGHT_ABORT|SDK_ALREADY_LOADED|SDK_DRY_ONLY_OK|SDK_A7R3A_PORT_QUIT') { break }
    if ((Get-Date) -ge $verdictDeadline) { $verdictTimedOut = $true; break }
    Start-Sleep -Milliseconds 250
}
Save-StatusLog $dump.Text
$verdictRc = Show-Verdict $lastLog
if ($dump.ExitCode -ne 0) {
    Write-Host "`n[FAIL] 读取相机状态失败（exit=$($dump.ExitCode)）；无法证明注入后的状态。" -ForegroundColor Red
    if ($verdictRc -eq 0) { $verdictRc = 1 }
}

# The final log is the admission gate, not an advisory.  Green output is only
# allowed after the live-state checks pass; WARN/FAIL means the camera state
# could not be proven and must not be presented as success.
if ($verdictRc -ne 0) {
    if ($verdictTimedOut) {
        Write-Host "`n[WAIT] 等待 $verdictTimeoutSec 秒仍未见终态标记，可能仍在进行 LUT/SD 初始化。" -ForegroundColor Yellow
        Write-Host "       未证明成功，也未证明崩溃；不要立即重复注入。先用 .\test.ps1 -Log 查看，必要时再冷启动。" -ForegroundColor Yellow
    } else {
        Write-Host "`n[FAIL] 注入后的状态未通过日志校验（exit=$verdictRc）。" -ForegroundColor Red
        Write-Host "       不要按“成功”使用；先导出日志（.\test.ps1 -Log）并拔电池冷启动。" -ForegroundColor Yellow
    }
    try { Stop-Transcript | Out-Null } catch { }
    exit $verdictRc
}
if ($OneClick) {
    Write-Host "   ====================================================================" -ForegroundColor Green
    Write-Host " ####  #   #   ####   ####  #####   ####   ####  #####  #   #  #" -ForegroundColor Green
    Write-Host "#      #   #  #      #      #      #      #      #      #   #  #" -ForegroundColor Green
    Write-Host " ####  #   #  #      #      ####    ####   ####  ####   #   #  #" -ForegroundColor Green
    Write-Host "    #  #   #  #      #      #          #      #  #      #   #  #" -ForegroundColor Green
    Write-Host "####    ###    ####   ####  #####  ####   ####   #       ###   #####" -ForegroundColor Green
    Write-Host "   ====================================================================" -ForegroundColor Green
    Write-Host ""
    Write-Host "  [OK] 注入完成并通过日志校验；相机上按 MENU -> 第 7 个大类。" -ForegroundColor Green
    Write-Host "  [OK] 卸载：卸载.cmd；异常：拔电池 10 秒冷启动。" -ForegroundColor DarkGray
    try { Stop-Transcript | Out-Null } catch { }
}
exit 0
} finally {
    Restore-DriverIfBound
    # An exit from a finally block overrides the pending exit code in
    # Windows PowerShell 5.1.  Surface a failed driver restore even when the
    # injection itself would otherwise return green/0.
    if ($script:driverRestoreRc -ne 0) { exit $script:driverRestoreRc }
}
