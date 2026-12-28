#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""One-command host simulation test for a7r3_shoot_assist_core.c.

Usage (from expanded-menu/ or any working directory):
    python tools/run_sa_host_tests.py

Requires Python 3.8+ and `pip install ziglang` (ziglang is used only as a C
compiler; no network access is needed once installed).

Builds a freestanding x86_64 Windows executable linked directly against
kernel32.dll (bypasses zig libc/compiler_rt cache reads outside the workspace)
and runs the camera simulation suite (DOF, FMEM, TB, EV/LUT bracket, timelapse, config codec).
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    build_dir = ROOT / "build"
    cache_g = build_dir / "zig-cache" / "global"
    cache_l = build_dir / "zig-cache" / "local"
    for d in (build_dir, cache_g, cache_l):
        d.mkdir(parents=True, exist_ok=True)

    kernel32 = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32" / "kernel32.dll"
    exe = build_dir / "test_shoot_assist_core.exe"

    cmd = [
        sys.executable, "-m", "ziglang", "cc",
        "-target", "x86_64-windows-gnu",
        "-O2", "-Wall", "-Wextra", "-Werror",
        "-nostdlib", "-ffreestanding", "-fno-builtin",
        "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
        "-DSA_HOST_WIN32_SHIM",
        "-Wl,-e,mainCRTStartup",
        str(ROOT / "local" / "modules" / "a7r3_shoot_assist_core.c"),
        str(ROOT / "local" / "modules" / "a7r3_config_parse.c"),
        str(ROOT / "tests" / "test_shoot_assist_core.c"),
        str(kernel32),
        "-o", str(exe),
    ]
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(cache_g)
    env["ZIG_LOCAL_CACHE_DIR"] = str(cache_l)

    print("[1/2] Building host simulation test ...")
    rc = subprocess.call(cmd, cwd=str(ROOT), env=env)
    if rc != 0:
        print(f"[X] Build failed (rc={rc})")
        return rc

    print("[2/2] Running simulation ...")
    rc = subprocess.call([str(exe)], cwd=str(ROOT), env=env)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
