#!/usr/bin/env python3
"""One-click ARM cross-build for the A7R3A shoot-assist build (pure RAM .so).

Does NOT require the firmware glibc files (libc/libdl/libpthread-2.11.2.so) or the
unpublished P5 source tree.  Uses zig cc + bundled compiler_rt_pic.a and runs the
repo's mandatory DT_RELCOUNT->DT_DEBUG doctor fix and undefined-symbol check.

Usage (from expanded-menu/):
    python tools/build_sa_arm.py [out.so]

Requirements: `pip install ziglang` (or set ZIG_CC to a zig cc executable prefix).
"""

import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
STAGE = ROOT / "build" / "sa_src"
BUILD_DIR = ROOT / "build"


def stage_sources() -> None:
    for sub in ("core", "modules"):
        out = STAGE / sub
        if out.exists():
            shutil.rmtree(out)
        out.mkdir(parents=True)
        src_v = ROOT / "vendor" / "upstream-src" / sub
        src_l = ROOT / "local" / sub
        if src_v.is_dir():
            for f in src_v.iterdir():
                if f.is_file():
                    shutil.copy2(f, out / f.name)
        for f in src_l.iterdir():
            if f.is_file():
                if f.name == "a7r3_display_cal_compat.c":
                    continue  # superseded by local/modules/a7r3_display_cal.c
                shutil.copy2(f, out / f.name)
    kmod_out = STAGE / "kmod"
    kmod_out.mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT / "kmod" / "fl4" / "fl4_abi.h", kmod_out / "a7r3_fl4_abi.h")


def main() -> int:
    out_so = Path(sys.argv[1]) if len(sys.argv) > 1 else (BUILD_DIR / "addon_lut_sa.so")
    out_so.parent.mkdir(parents=True, exist_ok=True)

    # Keep zig's global/local caches inside the workspace (avoids Windows ACL
    # denials on AppData cache paths under sandboxed shells).
    cache_root = BUILD_DIR / "zig-cache"
    env = os.environ.copy()
    env["ZIG_GLOBAL_CACHE_DIR"] = str(cache_root / "global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(cache_root / "local")
    env["PYTHONIOENCODING"] = "utf-8"
    Path(env["ZIG_GLOBAL_CACHE_DIR"]).mkdir(parents=True, exist_ok=True)
    Path(env["ZIG_LOCAL_CACHE_DIR"]).mkdir(parents=True, exist_ok=True)

    if os.environ.get("ZIG_CC"):
        cc_cmd = os.environ["ZIG_CC"].split()
    else:
        cc_cmd = [sys.executable, "-m", "ziglang", "cc"]

    stage_sources()
    src_dir = STAGE

    sources = [
        ROOT / "local" / "a7r3a_entry.c",
        ROOT / "local" / "a7r3a_stubs.c",
    ]
    sources += sorted((src_dir / "core").glob("*.c"))
    sources += sorted(
        p for p in (src_dir / "modules").glob("*.c")
        if p.name != "a7r3_display_cal_compat.c"
    )

    zargs = [
        *cc_cmd,
        "-target", "arm-linux-gnueabi", "-mcpu=cortex_a9", "-mfloat-abi=soft",
        "-shared", "-fPIC", "-O2", "-nostdlib", "-ffreestanding", "-fno-builtin",
        "-fno-exceptions", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
        "-fvisibility=hidden",
        "-DA7R3A_PB_NO_DISPTYPE",
        "-I", str(src_dir),
        "-I", str(src_dir / "core"),
        "-I", str(src_dir / "modules"),
        "-I", str(src_dir / "legacy"),
        "-I", str(src_dir / "kmod"),
        "-I", str(ROOT / "include"),
        "-o", str(out_so),
    ] + [str(p) for p in sources] + [str(ROOT / "sysroot" / "libcompiler_rt_pic.a")]

    print(f"[1/4] Compiling {len(sources)} C sources -> {out_so.name}")
    r = subprocess.run(zargs, cwd=str(ROOT), env=env)
    if r.returncode != 0:
        print("compile failed", file=sys.stderr)
        return r.returncode

    print("[2/4] so_doctor.py fix (DT_RELCOUNT -> DT_DEBUG)")
    r = subprocess.run([sys.executable, str(ROOT / "tools" / "so_doctor.py"), "fix", str(out_so)],
                       cwd=str(ROOT), env=env)
    if r.returncode != 0:
        return r.returncode

    print("[3/4] undef_check.py (strong undefined symbols must be 0)")
    r = subprocess.run([sys.executable, str(ROOT / "tools" / "undef_check.py"), str(out_so)],
                       cwd=str(ROOT), env=env)
    if r.returncode != 0:
        return r.returncode

    print(f"[4/4] OK: {out_so} ({out_so.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
