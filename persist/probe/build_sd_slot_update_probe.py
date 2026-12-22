#!/usr/bin/env python3
"""Host-only offline builder for the single-DSO SLOT_A.MF update/read probe.

Builds one ARM ET_DYN freestanding DSO from
persist/probe/a7r3_sd_slot_update_probe.c (embeds exact old seq1 + new seq2
160-byte SLOT_A.MF manifests).  Never executes the DSO.

Usage (offline, no camera/USB/ARM): python -B persist/probe/build_sd_slot_update_probe.py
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
SRC = PROBE_DIR / "a7r3_sd_slot_update_probe.c"
BUILD = ROOT / "build" / "persist-loader"
DSO = BUILD / "a7r3_sd_slot_update_probe.so"
REPORT = BUILD / "a7r3_sd_slot_update_probe_build.json"
MAX_DSO = 32768


def _load_base_builder():
    spec = importlib.util.spec_from_file_location("a7r3_probe_build_base", PROBE_DIR / "build_probe.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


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
    version = subprocess.run([zig, "version"], cwd=str(ROOT), env=env,
                             capture_output=True, text=True, errors="replace",
                             timeout=120).stdout.strip()
    out_path = out_dir / DSO.name
    cmd = [zig, "cc", "-target", "arm-linux-gnueabi", "-mcpu=cortex_a9",
           "-mfloat-abi=soft", "-Os", "-std=gnu99", "-Wall", "-Wextra", "-Werror",
           "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
           "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
           "-ffunction-sections", "-fdata-sections", "-nostdlib", "-fPIC",
           "-fvisibility=hidden", "-shared", "-Wl,--no-gc-sections",
           "-Wl,--build-id=none", "-s", "-DA7R3_SD_PROBE_DSO=1",
           "-Wl,-soname,a7r3_sd_slot_update_probe.so", "-o", str(out_path), str(SRC)]
    p = subprocess.run(cmd, cwd=str(ROOT), env=env, capture_output=True, text=True,
                       errors="replace", timeout=600)
    if p.returncode != 0:
        raise base.BuildError(f"build failed (rc={p.returncode}):\n{(p.stderr or p.stdout)[-3000:]}")
    data = out_path.read_bytes()
    if not (0 < len(data) <= MAX_DSO):
        raise base.BuildError(f"DSO size {len(data)} outside 1..{MAX_DSO}")
    shape = base.check_probe_dso(data)
    report = {
        "format": "a7r3-sd-slot-update-probe-build-v1",
        "built_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "compiler": "zig cc", "compiler_version": version,
        "source": "persist/probe/a7r3_sd_slot_update_probe.c",
        "source_sha256": hashlib.sha256(SRC.read_bytes()).hexdigest(),
        "embedded": {
            "old_manifest": "build/persist-sd-candidate/A7R3EXT/PERSIST/SLOT_A.MF",
            "new_manifest": "build/persist-update-A2/A7R3EXT/PERSIST/SLOT_A.MF",
            "old_size": 160, "new_size": 160,
            "old_sha256": "4d33669ba3bb417073aa58e54fe033402e4606e07d34b3a18e4f7207652f4222",
            "new_sha256": "bf072cf0c2aba72963af40f99d433e075bd7d6ba6440ae80a089ac60bcedb2a8",
            "new_digest_hex": "32654ac1cdc6eace8769507257f8344b3c8059832cbc66334ed59be2bb5ad2f1",
        },
        "artifacts": {"dso": {
            "path": str(out_path.relative_to(ROOT)).replace("\\", "/"),
            "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "md5": hashlib.md5(data).hexdigest(), "elf": shape, "command": cmd,
        }},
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
    a = rep["artifacts"]["dso"]
    print(f"{a['path']} size={a['size']} sha256={a['sha256']}")
    print(f"report: {REPORT.relative_to(ROOT).as_posix()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
