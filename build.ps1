# build.ps1 - A7R3A port of a7r3-ram-extension-menu (from scratch)
#
# Pipeline:  vendor (pristine HEAD)  ->  build/src (rebase)  ->  .so  ->  doctor checks
#
#   .\build.ps1                 full build
#   .\build.ps1 -RebaseOnly     only regenerate build/src
#   .\build.ps1 -Core           original 6 modules only (no gesture/frame_mask/lut)

param(
    [switch]$RebaseOnly,
    [switch]$Core,
    [switch]$Minimal,
    [switch]$Release,
    [string]$Out = "",
    [string]$P5 = ""
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
Set-Location $root

$py   = "C:\Espressif\tools\python\python.exe"
if (-not (Test-Path -LiteralPath $py -ErrorAction SilentlyContinue)) { $py = "python" }
# zig lookup: honour ZIG_EXE first, then the shared toolchain, then the bundled copy.
# Every probe uses -ErrorAction SilentlyContinue so an unreadable candidate path
# (ACL / sandbox) falls through instead of aborting the build.
$zig = ""
$zigCandidates = @()
if ($env:ZIG_EXE) { $zigCandidates += $env:ZIG_EXE }
$zigCandidates += @(
    (Join-Path $root ".toolchain\ziglang\zig.exe"),
    (Join-Path $root ".toolchain\zig.exe"),
    "C:\Users\12198\Documents\deepseek-harness\default-workspace\.toolchain\ziglang\zig.exe"
)
foreach ($c in $zigCandidates) {
    if ($c -and (Test-Path -LiteralPath $c -ErrorAction SilentlyContinue)) { $zig = $c; break }
}
if (-not $zig) { throw "zig not found (set ZIG_EXE, or put zig.exe in .toolchain\ziglang\)" }

$src  = Join-Path $root "build\src"
$sys  = Join-Path $root "sysroot"

# This repository no longer ships the firmware-derived glibc copies that the
# link step needs.  Using the prebuilt addon_*.so is fine; rebuilding requires
# extracting libc/libdl/libpthread from your own camera dump (sysroot\README.md).
foreach ($n in "libc-2.11.2.so", "libdl-2.11.2.so", "libpthread-2.11.2.so") {
    if (-not (Test-Path (Join-Path $sys $n))) {
        throw ("sysroot\$n 缺失：本仓库不分发固件派生库。用 prebuilt/dist 里的 .so 即可；" +
               "要重编就自行从相机 dump 提取 glibc 放到 sysroot\（见 sysroot\README.md）")
    }
}
if (-not $Out) { $Out = Join-Path $root ("build\" + ($(if ($Core) { "addon_core" } else { "addon_all" }) + ".so")) }

# ---------------------------------------------------------------- 1. rebase
Write-Host "[1/4] rebase: vendor -> build/src" -ForegroundColor Cyan
# The P5 tree only supplies CARRIED offsets; look for it in the usual places.
if (-not $P5) {
    foreach ($c in @(
        $env:A7R3A_P5_SRC,
        (Join-Path $root "..\A7R3A-Expanded-Menu-P5\src"),
        (Join-Path $root "..\_x_p1\A7R3A-Expanded-Menu-P5-main\src"),
        (Join-Path $root "..\port\_x_p1\A7R3A-Expanded-Menu-P5-main\src"),
        (Join-Path $root "..\..\_x_p1\A7R3A-Expanded-Menu-P5-main\src")
    )) {
        if ($c -and (Test-Path -LiteralPath $c -ErrorAction SilentlyContinue)) {
            $P5 = (Resolve-Path -LiteralPath $c).Path
            break
        }
    }
}
if (-not $P5) { throw "P5 source not found; pass -P5 <...\A7R3A-Expanded-Menu-P5-main\src> or set A7R3A_P5_SRC" }
& $py (Join-Path $root "tools\merge_port.py") `
    --base (Join-Path $root "vendor\upstream-src") `
    --port $P5 `
    --out $src | Select-Object -First 4
& $py (Join-Path $root "tools\port_patches.py") $src
# A ported feature whose anchor vanished must stop here: the .so would build,
# inject, and silently behave as "the feature is off".
if ($LASTEXITCODE -ne 0) { throw "port_patches.py failed (strict marker missing) - fix the anchor before building" }

# Project overrides: local\modules\* replaces the merged copy.  The V1.31
# multi-pack LUT loader and the SD pack selector live there.
$ov = Join-Path $root "local\modules"
if (Test-Path $ov) {
    Get-ChildItem $ov -File | ForEach-Object { Copy-Item $_.FullName (Join-Path $src "modules") -Force }
    Write-Host ("    overrides: " + (Get-ChildItem $ov -File).Count + " file(s) from local\modules")
}
# V1.50: whole-file core overrides (fb panel compositor, stride-aware draw,
# key-intercept callbacks).  Same mechanism as local\modules: the merged copy
# in build\src is replaced at build time.
$ovc = Join-Path $root "local\core"
if (Test-Path $ovc) {
    Get-ChildItem $ovc -File | ForEach-Object { Copy-Item $_.FullName (Join-Path $src "core") -Force }
    Write-Host ("    overrides: " + (Get-ChildItem $ovc -File).Count + " file(s) from local\core")
}

# LUT ABI header: kmod\fl4\fl4_abi.h is the single source of truth for both the
# kernel module and the user-space a7r3_lut.c.  vendor\ still carries the older
# A7R3 copy (no CATALOG_RESET, 24-look limits), so overwrite it here.
$kabi = Join-Path $root "kmod\fl4\fl4_abi.h"
if (Test-Path $kabi) {
    Copy-Item $kabi (Join-Path $src "kmod\a7r3_fl4_abi.h") -Force
    Write-Host "    abi   : kmod\fl4\fl4_abi.h"
}
if ($RebaseOnly) { return }

# ---------------------------------------------------------------- 2. compile
Write-Host "[2/4] compile" -ForegroundColor Cyan
if ($Minimal) {
    $Out = Join-Path $root "build\addon_min.so"
    $sources = @(
        (Join-Path $root "local\min_entry.c"),
        (Join-Path $src "core\a7r3_sys.c")
    )
} else {
$sources = @(
    (Join-Path $root "local\a7r3a_entry.c"),
    (Join-Path $root "local\a7r3a_stubs.c"),
    (Join-Path $src "core\a7r3_sys.c"),
    (Join-Path $src "core\a7r3_input.c"),
    (Join-Path $src "core\a7r3_fb.c"),
    (Join-Path $src "core\a7r3_draw.c"),
    (Join-Path $src "modules\a7r3_native_tab7.c"),
    (Join-Path $src "modules\a7r3_menu_touch.c"),
    (Join-Path $src "modules\a7r3_dual_hud.c")
)
if ($Release) {
    # proven-on-device set: fb + input + dual_hud + pb_focus + touch + tab7.
    # shutter_sfx / gesture / frame_mask / lut stay as weak stubs.
    # Release = everything proven on the device. LUT and the frame mask stay
    # stubbed: both need object layouts that differ from A7R3.
    $sources += @(
        (Join-Path $src "modules\a7r3_pb_focus.c"),
        (Join-Path $src "modules\a7r3_shutter_sfx.c"),
        (Join-Path $src "modules\a7r3_gesture.c")
    )
    $Out = Join-Path $root "build\addon_release.so"
} else {
    $sources += @(
        (Join-Path $src "modules\a7r3_pb_focus.c"),
        (Join-Path $src "modules\a7r3_shutter_sfx.c"),
        (Join-Path $src "modules\a7r3_perf_fix.c")
    )
}
if ((-not $Core) -and (-not $Release)) {
    $sources += @(
        (Join-Path $src "modules\a7r3_gesture.c"),
        (Join-Path $src "modules\a7r3_frame_mask.c"),
        (Join-Path $src "modules\a7r3_lut.c"),
        # V1.50: live-view LUT sidebar + its display-calibration compat query
        (Join-Path $src "modules\a7r3_lut_view.c"),
        (Join-Path $src "modules\a7r3_bulb14.c"),
        (Join-Path $src "modules\a7r3_staple_track.c"),
        (Join-Path $src "modules\a7r3_display_cal_compat.c"),
        # V1.77: 5GHz Wi-Fi channel selector (pure RAM; fails closed on its own)
        (Join-Path $src "modules\a7r3_wifi5g.c"),
        # V1.78: focus bracketing (needs the toast overlay + the SFX shot counter)
        (Join-Path $src "modules\a7r3_focus_bracket.c")
    )
}
}
# V1.78: the frame-buffer toast is compiled out by default; focus bracketing uses
# it for its "PRESS SHUTTER / n of N" feedback, so enable it for the full build
# only (Release and Core stay byte-for-byte what they were).
$extra_defs = @()
if ((-not $Core) -and (-not $Release) -and (-not $Minimal)) {
    $extra_defs += '-DA7R3_FB_ENABLE_TOAST=1'
}

$zargs = @(
    '-target', 'arm-linux-gnueabi', '-mcpu=cortex_a9', '-mfloat-abi=soft',
    '-shared', '-fPIC', '-O2', '-nostdlib', '-ffreestanding', '-fno-builtin',
    '-fno-exceptions', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
    '-fvisibility=hidden',
    # pb_focus's GetDispType hook has no valid R3A target: the GOT slot it uses
    # is bound to ~WrapperSettingUtil and the "real" address is mid-function.
    # Upstream already guards the block with this macro; P5 shipped the same way.
    '-DA7R3A_PB_NO_DISPTYPE',
    '-I', $src,
    '-I', (Join-Path $src "core"),
    '-I', (Join-Path $src "modules"),
    '-I', (Join-Path $src "legacy"),
    '-I', (Join-Path $src "kmod"),
    '-I', (Join-Path $root "include"),
    '-o', $Out
) + $extra_defs + $sources + @(
    (Join-Path $sys "libc-2.11.2.so"),
    (Join-Path $sys "libdl-2.11.2.so"),
    (Join-Path $sys "libpthread-2.11.2.so")
)

& $zig cc @zargs
if ($LASTEXITCODE -ne 0) { throw "compile failed" }

# ------------------------------------------------------- 3. dt_relcount fix
# lld emits DT_RELCOUNT for the relative relocations; glibc 2.11.2's dlopen
# walks it and segfaults. Rewrite the tag to DT_DEBUG (ignored for a DSO).
Write-Host "[3/4] DT_RELCOUNT -> DT_DEBUG" -ForegroundColor Cyan
$env:PYTHONIOENCODING = 'utf-8'
& $py (Join-Path $root "tools\so_doctor.py") fix $Out | Select-Object -Last 1

# ------------------------------------------------------- 4. symbol sanity
# Strong undefined symbols make dlopen(RTLD_NOW) return NULL with no message.
Write-Host "[4/4] undefined-symbol check" -ForegroundColor Cyan
& $py (Join-Path $root "tools\undef_check.py") $Out
if ($LASTEXITCODE -ne 0) { throw "strong undefined symbols present" }

Write-Host ""
Write-Host "[OK] $Out ($((Get-Item $Out).Length) B)" -ForegroundColor Green





