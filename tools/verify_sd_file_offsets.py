#!/usr/bin/env python3
"""Verify the static A7R3A filesystem offsets in a7r3_sd_file.c against ELF.

Usage:
    A7R3A_LIB_DIR=C:\\path\\to\\rootfs\\lib python tools/verify_sd_file_offsets.py
    python tools/verify_sd_file_offsets.py --lib-dir C:\\path\\to\\rootfs\\lib

The two A7R3A fw1.00 libraries are pinned by SHA-256.  Every constant is
checked against the ELF dynsym st_value or relocation GOT slot that the source
comment cites; a mismatch or unexpected library hash fails the command.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
from rebase import Lib  # noqa: E402

SOURCE = ROOT / "local" / "modules" / "a7r3_sd_file.c"

PINNED_LIBS = {
    "libInfraFsys.so": "0cc7cd1f4cce3cbcc4359b3be9781bfb361f8cf828ec53cb703bee4a943e77c9",
    "libInfraMediaCommon.so": "b026875863016ae595844cc89f27bccc709efdabddc60b413251cd9b402c79f1",
}

FSYS_FUNCS = {
    "FSYS_GET_DRV_FROM_PATH": "fsys_GetDriveInfoFromPath",
    "FSYS_GET_DEV_MUTEX_ID": "fsys_GetDeviceMutexId",
    "FSYS_UNLOCK_DEVICE": "fsysDep_UnlockDevice",
    "FSYS_SET_CONTEXT": "fsysDep_SetContext",
    "FSYS_GET_MOUNT_DRIVES": "Fsys_GetMountDrives",
    "FSYS_PF2_FOPEN": "pf2_fopen",
    "FSYS_PF2_FREAD": "pf2_fread",
    "FSYS_PF2_FWRITE": "pf2_fwrite",
    "FSYS_PF2_FSEEK": "pf2_fseek",
    "FSYS_PF2_FSYNC": "pf2_fsync",
    "FSYS_PF2_MKDIR": "pf2_mkdir",
    "FSYS_PF2_FCLOSE": "pf2_fclose",
}

FSYS_GOTS = {
    "FSYS_TNTFS_FOPEN_GOT": "mcmn_drv_tntfs_fopen",
    "FSYS_TNTFS_FREAD_GOT": "mcmn_drv_tntfs_fread",
    "FSYS_TNTFS_FWRITE_GOT": "mcmn_drv_tntfs_fwrite",
    "FSYS_TNTFS_FSEEK_GOT": "mcmn_drv_tntfs_fseek",
    "FSYS_TNTFS_FCLOSE_GOT": "mcmn_drv_tntfs_fclose",
    "FSYS_TNTFS_FSYNC_GOT": "mcmn_drv_tntfs_fsync_stream",
    "FSYS_TNTFS_MKDIR_GOT": "mcmn_drv_tntfs_mkdir",
}

MC_FUNCS = {
    "MC_TNTFS_FOPEN": "mcmn_drv_tntfs_fopen",
    "MC_TNTFS_FREAD": "mcmn_drv_tntfs_fread",
    "MC_TNTFS_FWRITE": "mcmn_drv_tntfs_fwrite",
    "MC_TNTFS_FSEEK": "mcmn_drv_tntfs_fseek",
    "MC_TNTFS_FCLOSE": "mcmn_drv_tntfs_fclose",
    "MC_TNTFS_FSYNC_STREAM": "mcmn_drv_tntfs_fsync_stream",
    "MC_TNTFS_MKDIR": "mcmn_drv_tntfs_mkdir",
}


def c_defines(text: str) -> dict[str, int]:
    return {
        m.group(1): int(m.group(2), 16)
        for m in re.finditer(
            r"^#define\s+([A-Z0-9_]+)\s+(0x[0-9A-Fa-f]+)UL\b", text, re.MULTILINE
        )
    }


def verify(lib_dir: Path) -> list[str]:
    problems: list[str] = []
    defines = c_defines(SOURCE.read_text(encoding="utf-8"))

    for name, want in PINNED_LIBS.items():
        path = lib_dir / name
        if not path.is_file():
            problems.append(f"missing library: {path}")
            continue
        got = hashlib.sha256(path.read_bytes()).hexdigest()
        if got != want:
            problems.append(f"{name}: SHA-256 {got} != pinned {want}")

    fsys = Lib(str(lib_dir / "libInfraFsys.so"))
    media = Lib(str(lib_dir / "libInfraMediaCommon.so"))

    def check_sym(lib: Lib, key: str, sym: str, label: str) -> None:
        hits = [s for _i, s in lib.by_name.get(sym, []) if s["st_value"]]
        if not hits:
            problems.append(f"{label} {key}: symbol {sym} not found")
            return
        got = hits[0]["st_value"]
        want = defines.get(key)
        if want is None:
            problems.append(f"{label} {key}: missing from source")
        elif got != want:
            problems.append(
                f"{label} {key}: source 0x{want:08X} != ELF {sym} 0x{got:08X}"
            )
        else:
            print(f"ok {label:12} {key:26} 0x{got:08X}  {sym}")

    def check_got(lib: Lib, key: str, sym: str) -> None:
        recs = [
            r for r in lib.rel_by_sym.get(sym, []) if r[3] in (".rel.plt", ".rel.dyn")
        ]
        if not recs:
            problems.append(f"GOT {key}: relocation for {sym} not found")
            return
        got = recs[0][4]
        want = defines.get(key)
        if want is None:
            problems.append(f"GOT {key}: missing from source")
        elif got != want:
            problems.append(
                f"GOT {key}: source 0x{want:08X} != ELF slot {sym} 0x{got:08X}"
            )
        else:
            print(f"ok GOT          {key:26} 0x{got:08X}  {sym}")

    for key, sym in FSYS_FUNCS.items():
        check_sym(fsys, key, sym, "libInfraFsys")
    for key, sym in FSYS_GOTS.items():
        check_got(fsys, key, sym)
    for key, sym in MC_FUNCS.items():
        check_sym(media, key, sym, "media")

    plt = fsys.elf.get_section_by_name(".plt")
    plt0 = plt["sh_addr"] if plt is not None else 0
    if defines.get("FSYS_PLT0_OFF") != plt0:
        problems.append(
            f"FSYS_PLT0_OFF: source 0x{defines.get('FSYS_PLT0_OFF', 0):08X} != .plt 0x{plt0:08X}"
        )
    else:
        print(f"ok .plt         FSYS_PLT0_OFF               0x{plt0:08X}")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--lib-dir",
        default=os.environ.get("A7R3A_LIB_DIR", ""),
        help="extracted A7R3A rootfs lib directory (or set A7R3A_LIB_DIR)",
    )
    args = parser.parse_args()
    if not args.lib_dir:
        print("error: --lib-dir or A7R3A_LIB_DIR is required", file=sys.stderr)
        return 2
    problems = verify(Path(args.lib_dir))
    if problems:
        print("sd-file offset check: FAIL", file=sys.stderr)
        for p in problems:
            print("  " + p, file=sys.stderr)
        return 1
    print("sd-file offset check: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
