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
    [string]$Gates = "",
    [switch]$Status,
    [switch]$Log,
    [switch]$Quit,
    [switch]$Arm,
    [switch]$Restore,
    [switch]$Force
)

$ErrorActionPreference = "Stop"
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }
$root = $PSScriptRoot
Set-Location $root

$py = "C:\Espressif\tools\python\python.exe"
if (-not (Test-Path $py)) { $py = "python" }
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
exit (Show-Verdict "$root\build\last.log")

