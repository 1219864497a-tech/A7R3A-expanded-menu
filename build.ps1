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

$py = if ($env:A7R3A_PYTHON) { $env:A7R3A_PYTHON } else { "python" }
# zig lookup: honour ZIG_EXE first, then the two repo-local locations.
# Every probe uses -ErrorAction SilentlyContinue so an unreadable candidate path
# (ACL / sandbox) falls through instead of aborting the build.
$zig = ""
$zigCandidates = @()
if ($env:ZIG_EXE) { $zigCandidates += $env:ZIG_EXE }
$zigCandidates += @(
    (Join-Path $root ".toolchain\ziglang\zig.exe"),
    (Join-Path $root ".toolchain\zig.exe")
)
foreach ($c in $zigCandidates) {
    if ($c -and (Test-Path -LiteralPath $c -ErrorAction SilentlyContinue)) { $zig = $c; break }
}
if (-not $zig) { throw "zig not found (set ZIG_EXE, or put zig.exe in .toolchain\ziglang\)" }

$src  = Join-Path $root "build\src"
$sys  = Join-Path $root "sysroot"

# This repository no longer ships the firmware-derived glibc copies that the
# link step needs.  Rebuilding requires extracting libc/libdl/libpthread from
# your own camera dump (sysroot\README.md).  Old prebuilt/dist binaries still
# lack the hardened markers and are deliberately rejected by the fixed host.
foreach ($n in "libc-2.11.2.so", "libdl-2.11.2.so", "libpthread-2.11.2.so") {
    if (-not (Test-Path (Join-Path $sys $n))) {
        throw ("sysroot\$n 缺失：本仓库不分发固件派生库；当前旧 prebuilt/dist 产物会被加固主机拒绝。" +
               "要重编就必须自行从相机 dump 提取 glibc 放到 sysroot\（见 sysroot\README.md）")
    }
}
$crt = Join-Path $sys "libcompiler_rt_pic.a"
if ((-not $Core) -and (-not $Release) -and (-not $Minimal) -and
    (-not (Test-Path -LiteralPath $crt))) {
    throw ("sysroot\libcompiler_rt_pic.a 缺失：完整构建的屏幕校色使用软浮点 double 运算，" +
           "需要该编译器运行时归档（见 sysroot\README.md 与 LICENSE.md）。")
}
if (-not $Out) { $Out = Join-Path $root ("build\" + ($(if ($Core) { "addon_core" } else { "addon_all" }) + ".so")) }

# ---------------------------------------------------------------- 1. rebase
Write-Host "[1/4] rebase: vendor -> build/src" -ForegroundColor Cyan
# The P5 tree only supplies CARRIED offsets; look for it in the usual places.
if (-not $P5) {
    foreach ($c in @(
        $env:A7R3A_P5_SRC,
        (Join-Path $root "tools\recovered_p5"),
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
if (-not $P5) { throw "P5 offsets/source not found; pass -P5 <...\A7R3A-Expanded-Menu-P5-main\src>, use tools\recovered_p5, or set A7R3A_P5_SRC" }
# Capture the full output first: piping a native command into
# Select-Object -First 4 can stop it early, and the old code never checked
# merge_port.py's exit code before compiling whatever was in build/src.
$mergeOut = & $py (Join-Path $root "tools\merge_port.py") `
    --base (Join-Path $root "vendor\upstream-src") `
    --port $P5 `
    --out $src
if ($LASTEXITCODE -ne 0) { throw "merge_port.py failed (exit=$LASTEXITCODE)" }
if ($mergeOut) { $mergeOut | Select-Object -First 4 }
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
# Remove a generated leftover from the old compat-stub build; merge_port does
# not delete files that disappeared from local/overrides.
$staleCompat = Join-Path $src "modules\a7r3_display_cal_compat.c"
if (Test-Path -LiteralPath $staleCompat) {
    Remove-Item -LiteralPath $staleCompat -Force
}
# A7R3A dual HUD fallback payload: the verified raw 2380 B payload is kept as
# ASCII base64 in local\*.b64 (no proprietary binary in git) and decoded into
# the generated module tree.  The runtime /tmp_bt payload still takes priority.
$dualB64 = Join-Path $root "local\dual_hud_payload.b64"
if (Test-Path -LiteralPath $dualB64) {
    $b64 = ((Get-Content -LiteralPath $dualB64 -Raw) -replace '\s', '')
    try { $payload = [Convert]::FromBase64String($b64) } catch { throw "invalid local\dual_hud_payload.b64" }
    if ($payload.Length -ne 2380) { throw "dual HUD fallback must be 2380 bytes, got $($payload.Length)" }
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try { $digest = ([BitConverter]::ToString($sha.ComputeHash($payload)) -replace '-', '').ToLowerInvariant() }
    finally { $sha.Dispose() }
    if ($digest -ne "bc3c2a74c332aa2ba294103c4f0f0212f05be3f17c85275053ca20bb443ef070") {
        throw "dual HUD fallback SHA-256 mismatch: $digest"
    }
    $hdr = New-Object System.Collections.Generic.List[string]
    $hdr.Add("#ifndef A7R3_DUAL_HUD_PAYLOAD_FALLBACK_H")
    $hdr.Add("#define A7R3_DUAL_HUD_PAYLOAD_FALLBACK_H")
    $hdr.Add("")
    $hdr.Add("#include <stdint.h>")
    $hdr.Add("")
    $hdr.Add("#define A7R3_DUAL_HUD_PAYLOAD_FALLBACK_LEN 2380u")
    $hdr.Add("")
    $hdr.Add("/* A7R3A viewStlrec.uxc-derived dual-HUD payload; generated during build. */")
    $hdr.Add("static const uint8_t a7r3_dual_hud_payload_fallback[A7R3_DUAL_HUD_PAYLOAD_FALLBACK_LEN] = {")
    for ($i = 0; $i -lt $payload.Length; $i += 16) {
        $take = [Math]::Min(16, $payload.Length - $i)
        $bytes = for ($j = 0; $j -lt $take; $j++) { '0x{0:x2}' -f $payload[$i + $j] }
        $comma = if ($i + 16 -lt $payload.Length) { ',' } else { '' }
        $hdr.Add("    " + ($bytes -join ', ') + $comma)
    }
    $hdr.Add("};")
    $hdr.Add("")
    $hdr.Add("#endif /* A7R3_DUAL_HUD_PAYLOAD_FALLBACK_H */")
    Set-Content -LiteralPath (Join-Path $src "modules\a7r3_dual_hud_payload.local.h") -Value $hdr -Encoding ASCII
    Write-Host ("    dual_hud: embedded A7R3A fallback ({0} B)" -f $payload.Length)
}
if ($RebaseOnly) { return }

# Every literal V2 runtime lookup emitted into the generated tree must be in
# the pinned A7R3A map.  A miss is fail-closed at runtime, but failing here
# avoids shipping a menu item that can never become ready.
& $py (Join-Path $root "tools\check_runtime_offsets.py") $src
if ($LASTEXITCODE -ne 0) { throw "runtime-offset gate failed" }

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
    # A7R3A runtime resolver imported from V2.10.  Newly ported modules use
    # it for symbols absent from the old static table; existing modules keep
    # their already-verified fixed offsets.
    (Join-Path $src "core\a7r3_rt.c"),
    (Join-Path $src "modules\a7r3_native_tab7.c"),
    (Join-Path $src "modules\a7r3_menu_touch.c"),
    (Join-Path $src "modules\a7r3_dual_hud.c")
)
if ($Release) {
    # Release: proven core set.  pb_focus and shutter_sfx are linked only so
    # an explicit i4/i5 bisect gate can use them; full_features is 0 here, so
    # the no-gate default never installs them.  gesture / perf_fix / frame_mask
    # / LUT / display_cal stay weak stubs and are not installed.
    $sources += @(
        (Join-Path $src "modules\a7r3_pb_focus.c"),
        (Join-Path $src "modules\a7r3_shutter_sfx.c")
    )
    $Out = Join-Path $root "build\addon_release.so"
} else {
    $sources += @(
        (Join-Path $src "modules\a7r3_pb_focus.c"),
        (Join-Path $src "modules\a7r3_shutter_sfx.c")
    )
    if (-not $Core) {
        # full build only: Core leaves perf_fix as a weak stub (entry installs
        # it only when A7R3A_FULL_BUILD is defined).
        $sources += (Join-Path $src "modules\a7r3_perf_fix.c")
    }
}
if ((-not $Core) -and (-not $Release)) {
    $sources += @(
        (Join-Path $src "modules\a7r3_gesture.c"),
        (Join-Path $src "modules\a7r3_frame_mask.c"),
        (Join-Path $src "modules\a7r3_lut.c"),
        # V1.50: live-view LUT sidebar; V1.81: real display-calibration module
        (Join-Path $src "modules\a7r3_lut_view.c"),
        (Join-Path $src "modules\a7r3_bulb14.c"),
        (Join-Path $src "modules\a7r3_staple_track.c"),
        (Join-Path $src "modules\a7r3_display_cal.c"),
        (Join-Path $src "modules\a7r3_config.c"),
        (Join-Path $src "modules\a7r3_config_parse.c"),
        # V2.10 SD read/write closure (double-exposure prerequisite; SD-only)
        # V2.10 double exposure (JPEG-only, default off) + integer codec
        (Join-Path $src "modules\a7r3_sw_jpeg.c"),
        (Join-Path $src "modules\a7r3_double_exp.c"),
        (Join-Path $src "modules\a7r3_sd_file.c"),
        (Join-Path $src "modules\a7r3_ev_dial.c"),
        # SA2: shoot assist (景深合成 / 焦点记忆 / 定时B门 / 延时 / 包围 / EV hold / SD config)
        (Join-Path $src "modules\a7r3_shoot_assist.c"),
        (Join-Path $src "modules\a7r3_shoot_assist_core.c"),
        # V1.77: 5GHz Wi-Fi channel selector (pure RAM; fails closed on its own)
        (Join-Path $src "modules\a7r3_wifi5g.c"),
        # V1.80: playback info-page luma waveform (needs the fb overlay API)
        (Join-Path $src "modules\a7r3_pb_wave.c"),
        # V2.10: rear LCD 60fps, using its verified runtime symbols
        (Join-Path $src "modules\a7r3_rear_lcd60.c"),
        # V2.10: live-view scope suite; optional module predicates are narrow stubs
        (Join-Path $src "modules\a7r3_lv_wave.c"),
        (Join-Path $src "modules\a7r3_v33_compat.c"),
        # V2.10: circular quick menu core + long-press multi-selector centre
        (Join-Path $src "modules\a7r3_radial_menu.c"),
        # V2.10: move the audio meter while a live-view scope is active
        (Join-Path $src "modules\a7r3_audio_pos.c"),
        # V2 focus-bracket engine + sidebar (default on; around-focus omitted on ABI3)
        (Join-Path $src "modules\a7r3_focus_bracket.c"),
        (Join-Path $src "modules\a7r3_focus_bracket_view.c")
    )
}
}

$zargs = @(
    '-target', 'arm-linux-gnueabi', '-mcpu=cortex_a9', '-mfloat-abi=soft',
    '-shared', '-fPIC', '-O2', '-nostdlib', '-ffreestanding', '-fno-builtin',
    '-fno-exceptions', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
    '-fvisibility=hidden',
    '-include', (Join-Path $src "core\a7r3_rt.h"),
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
) + $sources + @(
    (Join-Path $sys "libc-2.11.2.so"),
    (Join-Path $sys "libdl-2.11.2.so"),
    (Join-Path $sys "libpthread-2.11.2.so")
)
if ((-not $Minimal) -and (-not $Core) -and (-not $Release)) {
    # soft-float double helpers (__aeabi_dadd/__aeabi_dmul/...) for display cal
    $zargs += @($crt)
}

# Core/Release builds leave several helpers as weak stubs; only the full source
# set advertises the optional feature profile.
if (-not $Minimal -and -not $Core -and -not $Release) {
    $zargs = @('-DA7R3A_FULL_BUILD') + $zargs
}

& $zig cc @zargs
if ($LASTEXITCODE -ne 0) { throw "compile failed" }

# ------------------------------------------------------- 3. dt_relcount fix
# lld emits DT_RELCOUNT for the relative relocations; glibc 2.11.2's dlopen
# walks it and segfaults. Rewrite the tag to DT_DEBUG (ignored for a DSO).
Write-Host "[3/4] DT_RELCOUNT -> DT_DEBUG" -ForegroundColor Cyan
$env:PYTHONIOENCODING = 'utf-8'
$fixOut = & $py (Join-Path $root "tools\so_doctor.py") fix $Out
if ($LASTEXITCODE -ne 0) { throw "so_doctor.py fix failed (exit=$LASTEXITCODE)" }
$fixOut | Select-Object -Last 1

# ------------------------------------------------------- 4. symbol sanity
# Strong undefined symbols make dlopen(RTLD_NOW) return NULL with no message.
Write-Host "[4/4] undefined-symbol check" -ForegroundColor Cyan
& $py (Join-Path $root "tools\undef_check.py") $Out
if ($LASTEXITCODE -ne 0) { throw "strong undefined symbols present" }

Write-Host ""
Write-Host "[OK] $Out ($((Get-Item $Out).Length) B)" -ForegroundColor Green
