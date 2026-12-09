#!/usr/bin/env python3
"""Locate the A7R3A equivalents of the A7R3 kernel patch sites.

The upstream project patches a handful of instruction/data sites inside
av-cam.bin: native 4:3 aspect ratio, 14-bit BULB RAW and the BackupRead wrapper
they depend on.  Each upstream site ships with its original byte sequence, so
the port can search a local A7R3A av-cam.bin for the same (or nearly the same)
bytes before writing anything.

Usage:
    python tools/scan_r3a_sites.py --avcam <av-cam.bin> [--out docs/ASPECT-R3A.md]

Nothing is executed: this is a read-only byte search over a file you supply.
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

BASE = 0x635C6000  # A7R3A av-cam load base, same ORIL layout as A7R3

# --- upstream (A7R3 v3.10) definitions -----------------------------------
SA_ASPECT_ORIG = bytes([0x12, 0xb1, 0x02, 0x2a, 0x28, 0xd1, 0x10, 0xe0])
SA_ASPECT_PATCH = bytes([0x12, 0xb1, 0x02, 0x2a, 0x28, 0xd8, 0x10, 0xe0])

BACKUP_READ_ORIG = bytes([
    0x08, 0xb5, 0x04, 0x4b, 0x04, 0x4a, 0x7b, 0x44, 0x9b, 0x58,
    0x5b, 0x69, 0xd3, 0xf8, 0x98, 0x32, 0x98, 0x47, 0x08, 0xbd,
])

BASECROP_IDS = [0x000502DC, 0x000502D2, 0x000502D7]

BULB14_ORIG = bytes([
    0x2a, 0xd0, 0x90, 0xf8, 0x78, 0x30, 0x13, 0xf0,
    0x40, 0x0f, 0x29, 0xd0, 0x24, 0xe0, 0x04, 0xf5,
    0xc6, 0x43, 0xd3, 0xf8, 0x90, 0x30, 0x1b, 0xbb,
    0xd4, 0xf8, 0xf4, 0x34, 0x4e, 0x2b, 0x0a, 0xd0,
    0x04, 0xdc, 0x0b, 0x2b, 0x05, 0xd0, 0x35, 0x2b,
    0x1a, 0xd1, 0x06, 0xe0, 0x4f, 0x2b, 0x17, 0xd1,
    0x05, 0xe0, 0x37, 0x23, 0x04, 0xe0, 0x50, 0x23,
    0x02, 0xe0, 0x38, 0x23, 0x00, 0xe0, 0x51, 0x23,
    0xc4, 0xf8, 0xf4, 0x34, 0xd4, 0xf8, 0xf4, 0x04,
    0xc7, 0xf7, 0xcb, 0xfe, 0x01, 0x23, 0xc4, 0xf8,
    0xac, 0x39, 0xc4, 0xf8, 0x6c, 0x07, 0x70, 0xbd,
    0x94, 0xf8, 0xf6, 0x37, 0x00, 0x2b, 0xd6, 0xd0,
])

# Known-good A7R3A FL4 sites (used to sanity-check the base assumption).
FL4_SITES = {
    "coord": 0x63D8FBDE,
    "grid": 0x63D926F2,
    "pgamma": 0x63DBACD2,
    "photoa": 0x63B7ABE2,
    "photob": 0x63B7CFF6,
}


def va(off: int) -> int:
    return BASE + off


def find_all(hay: bytes, needle: bytes, limit: int = 32) -> list[int]:
    out = []
    start = 0
    while len(out) < limit:
        i = hay.find(needle, start)
        if i < 0:
            break
        out.append(i)
        start = i + 1
    return out


def fuzzy(hay: bytes, needle: bytes, max_diff: int, limit: int = 8) -> list[tuple[int, int]]:
    """Report (offset, differing-byte-count) for near matches of the whole needle."""
    hits: list[tuple[int, int]] = []
    n = len(needle)
    # Use a rare 8-byte window to seed candidates, then verify the full needle.
    seed = needle[4:12]
    for off in find_all(hay, seed, 100000):
        start = off - 4
        if start < 0 or start + n > len(hay):
            continue
        diff = sum(1 for a, b in zip(hay[start:start + n], needle) if a != b)
        if diff <= max_diff:
            hits.append((start, diff))
    hits.sort(key=lambda t: (t[1], t[0]))
    return hits[:limit]


def scan(avcam: Path) -> dict:
    hay = avcam.read_bytes()
    res: dict = {"file": str(avcam), "size": len(hay)}

    # sanity: do the known R3A FL4 site bytes match BASE+off?
    res["fl4_check"] = {}
    coord_va = FL4_SITES["coord"]
    off = coord_va - BASE
    if 0 <= off < len(hay):
        res["fl4_check"]["coord_bytes"] = hay[off:off + 12].hex()

    res["sa_aspect_exact"] = [(o, va(o)) for o in find_all(hay, SA_ASPECT_ORIG)]
    res["sa_aspect_fuzzy"] = [(o, va(o), d) for o, d in fuzzy(hay, SA_ASPECT_ORIG, 3)]
    res["backup_read_exact"] = [(o, va(o)) for o in find_all(hay, BACKUP_READ_ORIG)]
    res["backup_read_fuzzy"] = [(o, va(o), d) for o, d in fuzzy(hay, BACKUP_READ_ORIG, 4)]
    res["bulb14_fuzzy"] = [(o, va(o), d) for o, d in fuzzy(hay, BULB14_ORIG, 8)]

    crops = []
    for cid in BASECROP_IDS:
        pat = struct.pack("<I", cid)
        for o in find_all(hay, pat, 8):
            if o + 8 <= len(hay):
                dims = struct.unpack_from("<HH", hay, o + 4)[0:2]
                crops.append((o, va(o), cid, dims))
    res["basecrop"] = crops
    return res


def render(res: dict) -> str:
    L = []
    L.append("# R3A 画幅 4:3 / B门 14-bit 站点定位报告（C0 静态阶段）")
    L.append("")
    L.append(f"- 输入镜像：`{res['file']}`（{res['size']} 字节）")
    L.append(f"- 假设基址：`0x{BASE:08X}`（与 FL4 站点一致，见下）")
    L.append("- 方法：用上游 A7R3 v3.10 的原始字节序列做精确 + 容错搜索，**不执行、不写任何东西**")
    L.append("")
    fl = res.get("fl4_check", {})
    L.append("## 0. 基址校验")
    L.append("")
    L.append(f"- 已知 coord 站点 `0x{FL4_SITES['coord']:08X}` 处镜像字节：`{fl.get('coord_bytes','(越界)')}`")
    L.append("- 该地址由 `BASE + 文件偏移` 得到；FL4 五个站点实机已通过，可沿用同一换算")
    L.append("")
    L.append("## 1. 原生 4:3（SA_PARAM_ASPECT_RATIO）")
    L.append("")
    L.append(f"- 上游原始签名 `{SA_ASPECT_ORIG.hex(' ')}` → 精确命中：{len(res['sa_aspect_exact'])} 处")
    for o, v in res["sa_aspect_exact"]:
        L.append(f"  - 文件偏移 `0x{o:X}` / VA `0x{v:08X}`")
    L.append(f"- 容错命中（≤3 字节差异）：{len(res['sa_aspect_fuzzy'])} 处")
    for o, v, d in res["sa_aspect_fuzzy"]:
        L.append(f"  - `0x{v:08X}`（偏移 `0x{o:X}`，差异 {d} 字节）")
    L.append("")
    L.append("## 2. BackupRead 包装（20 字节）")
    L.append("")
    L.append(f"- 精确命中：{len(res['backup_read_exact'])} 处；容错（≤4 字节）：{len(res['backup_read_fuzzy'])} 处")
    for o, v, d in res["backup_read_fuzzy"][:8]:
        L.append(f"  - `0x{v:08X}`（偏移 `0x{o:X}`，差异 {d} 字节）")
    L.append("")
    L.append("## 3. B门 14-bit（96 字节补丁区）")
    L.append("")
    L.append(f"- 容错命中（≤8 字节差异）：{len(res['bulb14_fuzzy'])} 处")
    for o, v, d in res["bulb14_fuzzy"]:
        L.append(f"  - `0x{v:08X}`（偏移 `0x{o:X}`，差异 {d} 字节）")
    L.append("")
    L.append("## 4. BaseCrop 4:3 尺寸表（3 组 id + dims）")
    L.append("")
    if res["basecrop"]:
        for o, v, cid, dims in res["basecrop"]:
            L.append(f"- id `0x{cid:08X}` @ `0x{v:08X}`（偏移 `0x{o:X}`），后面两个 u16 = {dims}")
    else:
        L.append("- 未命中：R3A 的尺寸表 id 与 A7R3 不同，需要在 R3A 上重新推导")
    L.append("")
    L.append("## 5. 判定")
    L.append("")
    exact = len(res["sa_aspect_exact"]) > 0
    near = len(res["sa_aspect_fuzzy"]) > 0 or len(res["bulb14_fuzzy"]) > 0
    if exact:
        L.append("- 4:3 主站点**精确命中**：可进入只读探针阶段（C1）。")
    elif near:
        L.append("- 有容错命中但无精确命中：**需逐条人工核对上下文**（相邻指令、调用关系），"
                 "确认后再做只读探针；本轮不写内存。")
    else:
        L.append("- 未命中：R3A 的等价站点不在同一形态，C 阶段以本报告收尾，"
                 "下一轮改用「函数级反汇编 + 调用图比对」继续。")
    L.append("")
    L.append("## 6. 结论与下一步")
    L.append("")
    L.append("- 本次只完成 C0（静态定位）。按计划，C1 需要先做只读探针 `.ko`，"
             "全 MATCH 才允许进入写入版。")
    L.append("- 在本轮发布（V1.50）里，4:3 与 B门 14-bit **不进入菜单**："
             "站点未形成闭环前写上机等于赌，和项目一贯的 fail-closed 原则冲突。")
    L.append("")
    return "\n".join(L)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--avcam", required=True)
    ap.add_argument("--out", default="")
    args = ap.parse_args()
    p = Path(args.avcam)
    if not p.is_file():
        print(f"not found: {p}", file=sys.stderr)
        return 2
    res = scan(p)
    text = render(res)
    if args.out:
        Path(args.out).write_text(text, encoding="utf-8")
        print(f"wrote {args.out}")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
