#!/usr/bin/env python3
"""One-click .cube -> A7R3A/A7R3 SD LUT pack.

Pipeline:
  1. call the vendored GPL-3.0 OKLab converter (tools/vendor/lniaen_lut)
  2. patch display names from an optional looks.json beside the input folder
  3. transcode every ZPLOOK01 entry exactly like local/modules/a7r3_lut.c
  4. validate the resulting ZVLOOK01 .bin against the camera's rules
  5. write a clean SD root folder and ZIP under build/lut-converted

The wrapper itself is project code (MIT); the vendored converter is GPL-3.0.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VENDOR = ROOT / "tools" / "vendor" / "lniaen_lut" / "cube_to_zplook.py"
DEFAULT_OUT = ROOT / "build" / "lut-converted"

ZPL_MAGIC = b"ZPLOOK01"
ZPL_HEADER = 24
ZPL_ENTRY = 2604
ZVL_MAGIC = b"ZVLOOK01"
ZVL_HEADER = 20
ZVL_ENTRY = 2156
MAX_LOOKS = 64


class ConversionError(RuntimeError):
    pass


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def _valid_utf8_name(raw: bytes, cap: int) -> bool:
    if not raw or raw[0] == 0 or raw.find(0) >= cap:
        return False
    used = raw.split(b"\0", 1)[0]
    if not used:
        return False
    try:
        text = used.decode("utf-8")
    except UnicodeDecodeError:
        return False
    return all(ord(ch) >= 0x20 and ord(ch) != 0x7F for ch in text)


def _check_zpl(blob: bytes) -> list[dict]:
    if len(blob) < ZPL_HEADER + 4 or blob[:8] != ZPL_MAGIC:
        raise ConversionError("转换器没有生成 ZPLOOK01 文件")
    ver, count, stride = struct.unpack_from("<III", blob, 8)
    if ver != 1 or stride != ZPL_ENTRY or not (1 <= count <= MAX_LOOKS):
        raise ConversionError(f"ZPLOOK01 头不合法: ver={ver} count={count} stride={stride}")
    if len(blob) != ZPL_HEADER + count * stride + 4:
        raise ConversionError("ZPLOOK01 文件长度不匹配")
    if crc32(blob[:-4]) != struct.unpack_from("<I", blob, len(blob) - 4)[0]:
        raise ConversionError("ZPLOOK01 总 CRC 不正确")
    out = []
    for i in range(count):
        off = ZPL_HEADER + i * stride
        e = blob[off:off + stride]
        if crc32(e[:-4]) != struct.unpack_from("<I", e, len(e) - 4)[0]:
            raise ConversionError(f"第 {i + 1} 条 ZPLOOK CRC 不正确")
        if not _valid_utf8_name(e[:32], 32) or not _valid_utf8_name(e[32:96], 64):
            raise ConversionError(f"第 {i + 1} 条名称不是合法 UTF-8")
        mask, flags = struct.unpack_from("<II", e, 112)
        if not (1 <= mask <= 15) or flags & ~2:
            raise ConversionError(f"第 {i + 1} 条 mask/flags 不合法: {mask:#x}/{flags:#x}")
        out.append({"index": i, "offset": off, "id": e[:32].split(b"\0", 1)[0].decode(),
                    "name": e[32:96].split(b"\0", 1)[0].decode(), "mask": mask, "flags": flags})
    return out


def _read_looks_json(input_path: Path) -> dict[str, str]:
    """Optional sidecar metadata. Only names are used; the cube files drive the math."""
    bases = [input_path.parent, input_path.parent.parent] if input_path.is_file() else [input_path, input_path.parent]
    for base in bases:
        p = base / "looks.json"
        if not p.is_file():
            continue
        try:
            data = json.loads(p.read_text(encoding="utf-8-sig"))
        except Exception:
            continue
        items = data.get("looks", data) if isinstance(data, dict) else data
        if not isinstance(items, list):
            continue
        names = {}
        for x in items:
            if isinstance(x, dict) and isinstance(x.get("id"), str):
                n = x.get("nameEn") or x.get("name")
                if isinstance(n, str) and n:
                    names[x["id"]] = n
        if names:
            return names
    return {}


def _patch_display_names(blob: bytearray, names: dict[str, str]) -> list[dict]:
    entries = _check_zpl(bytes(blob))
    for e in entries:
        n = names.get(e["id"])
        if not n:
            continue
        raw = n.encode("utf-8")
        if len(raw) >= 64:
            raw = raw[:63]
            while raw:
                try:
                    raw.decode("utf-8")
                    break
                except UnicodeDecodeError:
                    raw = raw[:-1]
        blob[e["offset"] + 32:e["offset"] + 96] = raw + b"\0" * (64 - len(raw))
        eoff = e["offset"]
        struct.pack_into("<I", blob, eoff + ZPL_ENTRY - 4,
                         crc32(bytes(blob[eoff:eoff + ZPL_ENTRY - 4])))
    struct.pack_into("<I", blob, len(blob) - 4, crc32(bytes(blob[:-4])))
    return _check_zpl(bytes(blob))


def _transcode_entry(e: bytes) -> bytes:
    """Mirror local/modules/a7r3_lut.c::zpl_entry_to_zvl byte-for-byte."""
    mask, flags = struct.unpack_from("<II", e, 112)
    if not mask or mask & ~15 or flags & ~2:
        raise ConversionError("ZPLOOK 条目 mask/flags 不合法")
    out = bytearray(ZVL_ENTRY)
    out[:96] = e[:96]
    struct.pack_into("<I", out, 96, mask)
    struct.pack_into("<I", out, 100, 1 if mask & 8 else 0)
    out[110] = flags
    out[112:130] = e[120:138]
    out[132:148] = e[156:172]
    prev = 0
    for j in range(96):
        y16 = struct.unpack_from("<I", e, 2196 + j * 4)[0]
        y10 = min(1023, (y16 + 32) >> 6)
        y10 = max(y10, prev)
        struct.pack_into("<I", out, 148 + j * 4, y10)
        prev = y10
    out[532:2152] = e[192:1812]
    struct.pack_into("<I", out, 2152, crc32(out[:2152]))
    return bytes(out)


def _validate_zvl(blob: bytes) -> list[dict]:
    if len(blob) < ZVL_HEADER + 4 or blob[:8] != ZVL_MAGIC:
        raise ConversionError("ZVLOOK01 魔数错误")
    ver, count, stride = struct.unpack_from("<III", blob, 8)
    if ver != 1 or stride != ZVL_ENTRY or not (1 <= count <= MAX_LOOKS):
        raise ConversionError("ZVLOOK01 头不合法")
    if len(blob) != ZVL_HEADER + count * stride + 4:
        raise ConversionError("ZVLOOK01 长度不合法")
    if crc32(blob[:-4]) != struct.unpack_from("<I", blob, len(blob) - 4)[0]:
        raise ConversionError("ZVLOOK01 总 CRC 错误")
    out = []
    for i in range(count):
        off = ZVL_HEADER + i * stride
        e = blob[off:off + stride]
        if crc32(e[:-4]) != struct.unpack_from("<I", e, 2152)[0]:
            raise ConversionError(f"第 {i + 1} 条 ZVLOOK CRC 错误")
        if not _valid_utf8_name(e[:32], 32) or not _valid_utf8_name(e[32:96], 64):
            raise ConversionError(f"第 {i + 1} 条 ZVLOOK 名称不合法")
        if not struct.unpack_from("<I", e, 96)[0] or struct.unpack_from("<I", e, 100)[0] > 1:
            raise ConversionError(f"第 {i + 1} 条 mask/grid_enabled 不合法")
        if e[110] > 2 or e[111] or e[130] or e[131]:
            raise ConversionError(f"第 {i + 1} 条保留/相对矩阵标志不合法")
        mat = struct.unpack_from("<9h", e, 112)
        coef = struct.unpack_from("<8h", e, 132)
        gam = struct.unpack_from("<96I", e, 148)
        grid = struct.unpack_from("<405I", e, 532)
        if any(x < -4096 or x > 4096 for x in mat):
            raise ConversionError(f"第 {i + 1} 条矩阵越界")
        if any(x < (-256 if j < 4 else 0) or x > 255 for j, x in enumerate(coef)):
            raise ConversionError(f"第 {i + 1} 条 coef 越界")
        if any(x > 1023 for x in gam) or any(gam[j] < gam[j - 1] for j in range(1, 96)):
            raise ConversionError(f"第 {i + 1} 条 gamma 非单调/越界")
        if any(x & ~0x007F7F7F for x in grid):
            raise ConversionError(f"第 {i + 1} 条 grid 有非法位")
        if not struct.unpack_from("<I", e, 100)[0] and any(grid):
            raise ConversionError(f"第 {i + 1} 条 grid 禁用但非零")
        out.append({"id": e[:32].split(b"\0", 1)[0].decode(),
                    "name": e[32:96].split(b"\0", 1)[0].decode(),
                    "grid_enabled": struct.unpack_from("<I", e, 100)[0],
                    "matrix_relative": e[110] == 2})
    return out


def _make_zvl(zpl: bytes) -> bytes:
    entries = _check_zpl(zpl)
    zvl_entries = []
    for e in entries:
        eoff = e["offset"]
        zvl_entries.append(_transcode_entry(zpl[eoff:eoff + ZPL_ENTRY]))
    blob = ZVL_MAGIC + struct.pack("<III", 1, len(entries), ZVL_ENTRY) + b"".join(zvl_entries)
    blob += struct.pack("<I", crc32(blob))
    _validate_zvl(blob)
    return blob


def _find_default_input() -> Path | None:
    candidates = [
        ROOT / "lut_cubes",
        Path.home() / "Downloads" / "lut-archive-64-luts" / "cubes",
        Path.home() / "Downloads" / "lut-archive-64-luts",
    ]
    for p in candidates:
        if p.is_dir() and any(p.rglob("*.cube")):
            return p
    return None


def _parse_metrics(log_text: str) -> list[dict]:
    rows = []
    pat = re.compile(r"\[\s*(\d+)/\d+\].*?\s+-> dE00=([0-9.]+) OKLab=([0-9.]+) skin=([0-9.]+)")
    for m in pat.finditer(log_text):
        rows.append({"index": int(m.group(1)), "de00": float(m.group(2)),
                     "oklab": float(m.group(3)), "skin": float(m.group(4))})
    return rows


def _write_readme(path: Path, name: str, count: int, sha256: str) -> None:
    path.write_text(f"""A7R3A / A7R3 LUT 预设包

文件：LUT\\{name}.bin
数量：{count} 个 look
SHA-256：{sha256}

用法：
1. 把本 ZIP 里的 LUT 文件夹解压到 SD 卡根目录。
   最终路径：<SD根>\\LUT\\{name}.bin
2. 重要：相机把所有 LUT 包合并，最多 64 个 look。
   本包已有 {count} 个 look。如果总数会超过 64，请先备份并移走其它 LUT 包
   （LUT\\ 和 ZVC\\ 里的 .bin/.zplook/.zpl 都算）。
3. 插卡开机并加载扩展菜单，进入：MENU -> 第7大类 -> 第3页 LUT。
4. 点“刷新 SD 卡 LUT 包”，选这个包，再在“自定义 LUT 风格”里选预设。

说明：
- 这是离线模型近似转换，不是索尼官方 LUT。A7R3A 的颜色没有做过端到端标定，
  机内效果应与原 .cube 接近但不保证逐像素相同，请在相机上实际确认。
- 源 .cube 的许可如果带有限制（例如本归档的 MITNC-1.0），转换后的文件仅建议
  本地私人使用，不要公开再分发或提交到仓库。

由 tools\\convert_cube_luts.py 生成。
""", encoding="utf-8")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="把 .cube 文件夹一键转成 A7R3A 相机可用的 LUT .bin")
    ap.add_argument("input", nargs="?", type=Path, help=".cube 文件或包含 .cube 的文件夹（默认自动找 lut_cubes 或 Downloads 归档）")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT, help=f"输出目录（默认 {DEFAULT_OUT}）")
    ap.add_argument("--name", default=None, help="输出包名（默认 A7R3-lut-pack-<数量>）")
    ap.add_argument("--iters", type=int, default=3, help="OKLab 拟合轮数（默认 3；1 更快但精度低些）")
    ap.add_argument("--source", choices=("std",), default="std",
                    help="cube 输入空间；当前 A7R3A 只接受 std（sRGB/Rec.709）")
    ap.add_argument("--abs-matrix", action="store_true", help="使用绝对矩阵（默认是相对矩阵，推荐默认）")
    args = ap.parse_args(argv)

    if not VENDOR.is_file():
        print("[X] 缺少 tools\\vendor\\lniaen_lut\\cube_to_zplook.py", file=sys.stderr)
        return 2
    try:
        import numpy  # noqa: F401
    except Exception:
        print("[X] 缺少 numpy。先运行：python -m pip install numpy", file=sys.stderr)
        return 2

    inp = args.input.expanduser().resolve() if args.input else _find_default_input()
    if inp is None or not inp.exists():
        print("[X] 没找到 .cube 文件夹。", file=sys.stderr)
        print("    请把 .cube 放到仓库的 lut_cubes\\ 文件夹，或双击后把文件夹拖到 cmd 上。", file=sys.stderr)
        return 2
    if inp.is_dir():
        cubes = sorted(p for p in inp.rglob("*.cube") if p.is_file())
        if not cubes:
            print(f"[X] 在 {inp} 里没有找到 .cube 文件", file=sys.stderr)
            return 2
        count = len(cubes)
    elif inp.is_file() and inp.suffix.lower() == ".cube":
        count = 1
    else:
        print("[X] 输入必须是 .cube 文件或其所在文件夹", file=sys.stderr)
        return 2
    if count > MAX_LOOKS:
        print(f"[X] 发现 {count} 个 .cube，但相机单次最多显示 {MAX_LOOKS} 个 look。", file=sys.stderr)
        print("    请删减到 64 个以内，或分批转换。", file=sys.stderr)
        return 3

    name = args.name or f"A7R3-lut-pack-{count}"
    name = name[:-4] if name.lower().endswith(".bin") else name
    if not name or any(ch in name for ch in '/\\:*?"<>|'):
        print("[X] 包名不合法（不能包含路径字符）", file=sys.stderr)
        return 2
    if len(name.encode("utf-8")) > 31:
        print("[X] 包名过长：相机菜单最多 31 个 UTF-8 字节", file=sys.stderr)
        return 2

    out_dir = args.out.expanduser().resolve()
    sd_lut = out_dir / "LUT"
    out_dir.mkdir(parents=True, exist_ok=True)
    sd_lut.mkdir(parents=True, exist_ok=True)
    raw = out_dir / f"{name}.zplook"
    log_path = out_dir / "convert.log"

    cmd = [sys.executable, "-u", str(VENDOR), "--source", args.source,
           "--iters", str(args.iters), "--no-sync-sd", "-o", str(raw)]
    if inp.is_file():
        cmd += ["--cube", str(inp)]
    else:
        cmd += ["--dir", str(inp)]
    if args.abs_matrix:
        cmd += ["--abs-matrix"]

    print("[*] 找到", count, "个 .cube：", inp)
    print("[*] 开始转换（约 3-6 秒/个，请稍候）...")
    env = os.environ.copy()
    env["PYTHONUTF8"] = "1"
    env["PYTHONIOENCODING"] = "utf-8"
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, encoding="utf-8", errors="replace",
                            env=env, cwd=str(ROOT))
    log_text = ""
    with log_path.open("w", encoding="utf-8") as log:
        assert proc.stdout is not None
        for line in proc.stdout:
            print(line, end="")
            log.write(line)
            log.flush()
            log_text += line
        proc.stdout.close()
    rc = proc.wait()
    if rc != 0 or not raw.is_file():
        print(f"[X] 转换器失败（exit {rc}）。完整日志：{log_path}", file=sys.stderr)
        return 4

    blob = bytearray(raw.read_bytes())
    names = _read_looks_json(inp)
    patched = _patch_display_names(blob, names)
    raw.write_bytes(blob)  # keep the named intermediate .zplook outside LUT/
    zvl = _make_zvl(bytes(blob))
    final = _validate_zvl(zvl)
    bin_path = sd_lut / f"{name}.bin"
    bin_path.write_bytes(zvl)
    digest = hashlib.sha256(zvl).hexdigest()

    metrics = {m["index"]: m for m in _parse_metrics(log_text)}
    looks = []
    for i, e in enumerate(final, 1):
        row = {"id": e["id"], "name": e["name"]}
        if i in metrics:
            row.update({k: v for k, v in metrics[i].items() if k != "index"})
        looks.append(row)
    manifest = {
        "generator": "tools/convert_cube_luts.py",
        "source_dir": str(inp),
        "converter": "lniaen/a7r3-ram-extension-menu tools/cube_to_zplook.py (GPL-3.0)",
        "source": args.source, "iters": args.iters, "matrix_relative": not args.abs_matrix,
        "name": name, "count": count, "bytes": len(zvl), "sha256": digest,
        "looks": looks,
    }
    (out_dir / f"{name}.manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")

    readme = out_dir / "README-SD.txt"
    _write_readme(readme, name, count, digest)
    zip_path = out_dir / f"{name}-sdcard.zip"
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(bin_path, f"LUT/{name}.bin")
        z.write(readme, "README-SD.txt")

    print("\n[OK] 转换完成并已通过相机格式校验")
    print(f"    look 数：{count}")
    print(f"    SD 文件：{bin_path}")
    print(f"    解压包 ：{zip_path}")
    print(f"    SHA-256：{digest}")
    print("    下一步：把 ZIP 解压到 SD 卡根目录；若卡里已有其它 LUT 包，先移走以免超过 64 个。")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except ConversionError as exc:
        print(f"[X] {exc}", file=sys.stderr)
        raise SystemExit(5)
