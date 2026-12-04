"""注入产物检查与修补工具。

    python tools/so_doctor.py check build/smoke2.so
    python tools/so_doctor.py fix build/smoke2.so          # DT_RELCOUNT → DT_DEBUG

`check` 按相机侧要求逐条判定一个 .so 能不能被 glibc 2.11.2 的 dlopen 接受。
`fix` 只做一件事：把 DT_RELCOUNT 改写成 DT_DEBUG（上游仓库记录的那个坑），
改动前自动备份，改完复查。
"""

from __future__ import annotations

import argparse
import shutil
import struct
import sys
from pathlib import Path

DT_NULL = 0
DT_NEEDED = 1
DT_RELCOUNT = 0x6FFFFFFA
DT_RELACOUNT = 0x6FFFFFF9
DT_DEBUG = 21
DT_TEXTREL = 22
DT_FLAGS = 30

TAG_NAMES = {
    0: "NULL", 1: "NEEDED", 2: "PLTRELSZ", 3: "PLTGOT", 4: "HASH", 5: "STRTAB",
    6: "SYMTAB", 7: "RELA", 8: "RELASZ", 9: "RELAENT", 10: "STRSZ", 11: "SYMENT",
    12: "INIT", 13: "FINI", 14: "SONAME", 15: "RPATH", 17: "REL", 18: "RELSZ",
    19: "RELENT", 20: "PLTREL", 21: "DEBUG", 22: "TEXTREL", 23: "JMPREL",
    25: "INIT_ARRAY", 26: "FINI_ARRAY", 27: "INIT_ARRAYSZ", 28: "FINI_ARRAYSZ",
    30: "FLAGS", 0x6FFFFEF5: "GNU_HASH", 0x6FFFFFF9: "RELACOUNT",
    0x6FFFFFFA: "RELCOUNT", 0x6FFFFFFB: "FLAGS_1",
}


def sections(d: bytes) -> list[dict]:
    shoff = struct.unpack_from("<I", d, 32)[0]
    shentsize = struct.unpack_from("<H", d, 46)[0]
    shnum = struct.unpack_from("<H", d, 48)[0]
    shstrndx = struct.unpack_from("<H", d, 50)[0]
    out = []
    for i in range(shnum):
        f = struct.unpack_from("<10I", d, shoff + i * shentsize)
        out.append(dict(name=f[0], typ=f[1], flags=f[2], addr=f[3], off=f[4],
                        size=f[5], link=f[6], info=f[7], align=f[8], entsize=f[9]))
    st = out[shstrndx]
    for s in out:
        end = d.index(b"\0", st["off"] + s["name"])
        s["sname"] = d[st["off"] + s["name"]:end].decode("latin1")
    return out


def dyn_entries(d: bytes, dyn: dict) -> list[tuple[int, int, int]]:
    """返回 [(文件偏移, tag, value)]，跳过 DT_NULL。"""
    out = []
    for i in range(dyn["size"] // 8):
        off = dyn["off"] + i * 8
        tag, val = struct.unpack_from("<iI", d, off)
        if tag == DT_NULL:
            break
        out.append((off, tag & 0xFFFFFFFF, val))
    return out


def cmd_check(path: Path) -> int:
    d = path.read_bytes()
    print(f"{path}   {len(d):,} B")
    problems: list[str] = []
    warns: list[str] = []

    if d[:4] != b"\x7fELF":
        print("  ✗ 不是 ELF")
        return 1
    if d[4] != 1:
        problems.append(f"不是 ELF32（class={d[4]}）")
    if d[5] != 1:
        problems.append(f"不是小端（data={d[5]}）")

    e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags = struct.unpack_from(
        "<HHIIIII", d, 16)
    print(f"  e_type={e_type}  e_machine={e_machine}  e_flags={e_flags:#010x}")
    if e_type != 3:
        problems.append(f"不是 ET_DYN（{e_type}）")
    if e_machine != 40:
        problems.append(f"不是 ARM（{e_machine}）")
    eabi = (e_flags >> 24) & 0xFF
    if eabi != 5:
        problems.append(f"EABI 版本 {eabi}，要求 5")
    if not (e_flags & 0x200):
        warns.append("没标 soft-float（EF_ARM_ABI_FLOAT_SOFT 未置位）")
    if e_flags & 0x400:
        problems.append("标了 hard-float（相机是 soft-float ABI）")

    secs = sections(d)
    by = {s["sname"]: s for s in secs}
    dyn = by.get(".dynamic")
    if not dyn:
        problems.append("没有 .dynamic —— 不是可加载的共享对象")
        dyn_entries_list = []
    else:
        dyn_entries_list = dyn_entries(d, dyn)

    needed, relcount, textrel = [], 0, False
    for _off, tag, val in dyn_entries_list:
        if tag == DT_NEEDED:
            needed.append(val)
        elif tag == DT_RELCOUNT:
            relcount += 1
        elif tag == DT_TEXTREL:
            textrel = True
    print(f"  DT_NEEDED={len(needed)}  DT_RELCOUNT={relcount}  TEXTREL={textrel}")
    if relcount:
        warns.append(f"存在 DT_RELCOUNT（{relcount} 个）—— 相机加载器可能不认，用 fix 改写")
    if textrel:
        problems.append("存在 DT_TEXTREL —— 会在只读代码段上重定位，加载大概率失败")
    if len(needed) > 1:
        warns.append(f"依赖 {len(needed)} 个外部库，确认相机里都有")

    # 导出符号
    symtab = by.get(".dynsym")
    exports = []
    if symtab and symtab["size"]:
        strtab = secs[symtab["link"]]
        for i in range(symtab["size"] // 16):
            o = symtab["off"] + i * 16
            sn, sv, ss, si, so, sh = struct.unpack_from("<IIIBBH", d, o)
            if sn == 0 or sv == 0:
                continue
            end = d.index(b"\0", strtab["off"] + sn)
            exports.append((d[strtab["off"] + sn:end].decode("latin1"), sv, ss))
    print(f"  导出符号 {len(exports)} 个")
    for n, v, s in exports[:10]:
        print(f"    {n:<28} {v:#010x} size={s} {'Thumb' if v & 1 else 'ARM'}")
    if len(exports) > 10:
        print(f"    … 另 {len(exports) - 10} 个")
    if not exports:
        warns.append("没有任何导出符号 —— 注入后无法被 dlsym 找到")

    print()
    for w in warns:
        print(f"  ⚠ {w}")
    for p in problems:
        print(f"  ✗ {p}")
    if problems:
        print("\n结论：不可注入")
        return 1
    print("\n结论：可以注入" + ("（有提醒项）" if warns else ""))
    return 0


def cmd_fix(path: Path) -> int:
    d = bytearray(path.read_bytes())
    secs = sections(bytes(d))
    by = {s["sname"]: s for s in secs}
    dyn = by.get(".dynamic")
    if not dyn:
        print("没有 .dynamic")
        return 1
    hits = [(off, v) for off, tag, v in dyn_entries(bytes(d), dyn) if tag == DT_RELCOUNT]
    if not hits:
        print("没有 DT_RELCOUNT，不需要改。")
        return 0

    backup = path.with_suffix(path.suffix + ".bak")
    shutil.copy2(path, backup)
    print(f"已备份 → {backup}")
    for off, val in hits:
        struct.pack_into("<i", d, off, DT_DEBUG)
        print(f"  {off:#08x}: DT_RELCOUNT(value={val}) → DT_DEBUG")
    path.write_bytes(bytes(d))
    print(f"已写回 {path}（{len(hits)} 处）")
    return 0


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=("check", "fix"))
    ap.add_argument("path")
    a = ap.parse_args(argv[1:])
    p = Path(a.path)
    if not p.exists():
        print(f"找不到 {p}")
        return 1
    return cmd_check(p) if a.cmd == "check" else cmd_fix(p)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
