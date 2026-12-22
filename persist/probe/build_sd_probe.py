#!/usr/bin/env python3
"""Host-only offline builder for the controlled SD write/verify probe DSOs.

Builds two ARM ET_DYN freestanding DSOs from persist/probe/a7r3_sd_write_probe.c
and never executes them:

  build/persist-loader/a7r3_sd_write_probe.so   write mode  (create ONE file)
  build/persist-loader/a7r3_sd_verify_probe.so  verify mode (read-only check)

Usage (offline, no camera/USB):  python -B persist/probe/build_sd_probe.py
Writes only under build/persist-loader/.
"""
from __future__ import annotations

import datetime
import hashlib
import importlib.util
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PROBE_DIR = Path(__file__).resolve().parent
SRC = PROBE_DIR / "a7r3_sd_write_probe.c"
BUILD = ROOT / "build" / "persist-loader"
WRITE_DSO = BUILD / "a7r3_sd_write_probe.so"
VERIFY_DSO = BUILD / "a7r3_sd_verify_probe.so"
REPORT = BUILD / "a7r3_sd_probe_build.json"
MAX_DSO = 32768


def _load_base_builder():
    spec = importlib.util.spec_from_file_location("a7r3_probe_build_base", PROBE_DIR / "build_probe.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _run(cmd, env, timeout=600):
    return subprocess.run(cmd, cwd=str(ROOT), env=env, capture_output=True, text=True,
                          errors="replace", timeout=timeout)


def build(out_dir: Path | None = None) -> dict:
    base = _load_base_builder()
    out_dir = Path(out_dir if out_dir is not None else BUILD).resolve()
    if out_dir != BUILD.resolve() and BUILD.resolve() not in out_dir.parents:
        raise base.BuildError(f"refusing build outside {BUILD}: {out_dir}")
    out_dir.mkdir(parents=True, exist_ok=True)
    zig = base.find_zig()
    if not zig:
        raise base.BuildError("no zig compiler found (set ZIG_EXE)")
    if not SRC.is_file():
        raise base.BuildError(f"missing source: {SRC}")
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(out_dir / "probe-zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(out_dir / "probe-zig-local")
    version = (_run([zig, "version"], env).stdout or "").strip()
    common = [zig, "cc", "-target", "arm-linux-gnueabi", "-mcpu=cortex_a9",
              "-mfloat-abi=soft", "-Os", "-std=gnu99", "-Wall", "-Wextra", "-Werror",
              "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
              "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
              "-ffunction-sections", "-fdata-sections", "-nostdlib", "-fPIC",
              "-fvisibility=hidden", "-shared", "-Wl,--no-gc-sections",
              "-Wl,--build-id=none", "-s", "-DA7R3_SD_PROBE_DSO=1"]
    artifacts = {}
    for key, out_path, soname, extra in (
            ("write_dso", out_dir / WRITE_DSO.name, "a7r3_sd_write_probe.so", []),
            ("verify_dso", out_dir / VERIFY_DSO.name, "a7r3_sd_verify_probe.so",
             ["-DPR_SD_MODE_VERIFY=1"])):
        cmd = common + [f"-Wl,-soname,{soname}"] + extra + ["-o", str(out_path), str(SRC)]
        p = _run(cmd, env)
        if p.returncode != 0:
            raise base.BuildError(f"{key} build failed (rc={p.returncode}):\n"
                                  f"{(p.stderr or p.stdout)[-3000:]}")
        data = out_path.read_bytes()
        if not (0 < len(data) <= MAX_DSO):
            raise base.BuildError(f"{key} size {len(data)} outside 1..{MAX_DSO}")
        shape = base.check_probe_dso(data)
        artifacts[key] = {
            "path": str(out_path.relative_to(ROOT)).replace("\\", "/"),
            "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "md5": hashlib.md5(data).hexdigest(), "elf": shape, "command": cmd,
        }
    report = {
        "format": "a7r3-sd-probe-build-v1",
        "built_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "compiler": "zig cc", "compiler_version": version,
        "source": "persist/probe/a7r3_sd_write_probe.c",
        "source_sha256": hashlib.sha256(SRC.read_bytes()).hexdigest(),
        "artifacts": artifacts,
    }
    (out_dir / REPORT.name).write_text(json.dumps(report, indent=2) + "\n",
                                       encoding="utf-8", newline="\n")
    return report


def main() -> int:
    try:
        rep = build()
    except Exception as exc:
        print(f"build failed: {exc}", file=sys.stderr)
        return 1
    for k in ("write_dso", "verify_dso"):
        a = rep["artifacts"][k]
        print(f"{a['path']} size={a['size']} sha256={a['sha256']}")
    print(f"report: {REPORT.relative_to(ROOT).as_posix()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
