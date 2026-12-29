#!/usr/bin/env python3
"""One-click .cube -> A7R3A/A7R3 SD LUT pack.

Pipeline:
  1. call the vendored GPL-3.0 OKLab converter (tools/vendor/lniaen_lut),
     either as one batch process (-j1, the original path) or one process per
     .cube in parallel (-j N; the default auto mode)
  2. patch display names from an optional looks.json beside the input folder
  3. transcode every ZPLOOK01 entry exactly like local/modules/a7r3_lut.c
  4. validate the resulting ZVLOOK01 .bin against the camera's rules
  5. build everything in a staging folder and only then replace the real
     files under build/lut-converted (a failed run never clobbers a good pack)

The wrapper itself is project code (GPL-3.0-only); the vendored converter is
GPL-3.0 and is always run as a separate process.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zipfile
import zlib
from concurrent.futures import ThreadPoolExecutor, as_completed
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
AUTO_JOBS_CAP = 8
GENERATOR_VERSION = 2


class ConversionError(RuntimeError):
    pass


def crc32(data: bytes | bytearray | memoryview) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def _valid_utf8_name(raw: bytes, cap: int) -> bool:
    if not raw or raw[0] == 0 or raw.find(b"\0") >= cap:
        return False
    used = raw.split(b"\0", 1)[0]
    if not used:
        return False
    try:
        text = used.decode("utf-8")
    except UnicodeDecodeError:
        return False
    return all(ord(ch) >= 0x20 and ord(ch) != 0x7F for ch in text)


def _check_zpl(blob: bytes | bytearray | memoryview) -> list[dict]:
    buf = memoryview(blob)
    if len(buf) < ZPL_HEADER + 4 or bytes(buf[:8]) != ZPL_MAGIC:
        raise ConversionError("转换器没有生成 ZPLOOK01 文件")
    ver, count, stride = struct.unpack_from("<III", buf, 8)
    if ver != 1 or stride != ZPL_ENTRY or not (1 <= count <= MAX_LOOKS):
        raise ConversionError(f"ZPLOOK01 头不合法: ver={ver} count={count} stride={stride}")
    if len(buf) != ZPL_HEADER + count * stride + 4:
        raise ConversionError("ZPLOOK01 文件长度不匹配")
    if crc32(buf[:-4]) != struct.unpack_from("<I", buf, len(buf) - 4)[0]:
        raise ConversionError("ZPLOOK01 总 CRC 不正确")
    out = []
    for i in range(count):
        off = ZPL_HEADER + i * stride
        e = bytes(buf[off:off + stride])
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
    entries = _check_zpl(blob)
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
                         crc32(memoryview(blob)[eoff:eoff + ZPL_ENTRY - 4]))
    struct.pack_into("<I", blob, len(blob) - 4, crc32(memoryview(blob)[:-4]))
    return _check_zpl(blob)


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


def _validate_zvl(blob: bytes | bytearray) -> list[dict]:
    buf = memoryview(blob)
    if len(buf) < ZVL_HEADER + 4 or bytes(buf[:8]) != ZVL_MAGIC:
        raise ConversionError("ZVLOOK01 魔数错误")
    ver, count, stride = struct.unpack_from("<III", buf, 8)
    if ver != 1 or stride != ZVL_ENTRY or not (1 <= count <= MAX_LOOKS):
        raise ConversionError("ZVLOOK01 头不合法")
    if len(buf) != ZVL_HEADER + count * stride + 4:
        raise ConversionError("ZVLOOK01 长度不合法")
    if crc32(buf[:-4]) != struct.unpack_from("<I", buf, len(buf) - 4)[0]:
        raise ConversionError("ZVLOOK01 总 CRC 错误")
    out = []
    for i in range(count):
        off = ZVL_HEADER + i * stride
        e = bytes(buf[off:off + stride])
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


def _make_zvl(zpl: bytes | bytearray) -> bytes:
    entries = _check_zpl(zpl)
    zvl_entries = []
    for e in entries:
        eoff = e["offset"]
        zvl_entries.append(_transcode_entry(bytes(zpl[eoff:eoff + ZPL_ENTRY])))
    blob = ZVL_MAGIC + struct.pack("<III", 1, len(entries), ZVL_ENTRY) + b"".join(zvl_entries)
    blob += struct.pack("<I", crc32(blob))
    _validate_zvl(blob)
    return blob


def _discover_cubes(inp: Path) -> list[Path]:
    """Same files and order as vendor collect_cubes_in_dir().

    Hidden ".*.cube" files are ignored by the vendor; matching that rule here
    keeps the look count (and therefore all later checks) in sync.
    """
    if inp.is_file():
        return [inp] if inp.suffix.lower() == ".cube" else []
    cubes = [
        p for p in inp.rglob("*")
        if p.is_file() and p.suffix.lower() == ".cube" and not p.name.startswith(".")
    ]
    cubes.sort(key=lambda p: p.relative_to(inp).as_posix().lower())
    return cubes


def _find_default_input() -> Path | None:
    candidates = [
        ROOT / "lut_cubes",
        Path.home() / "Downloads" / "lut-archive-64-luts" / "cubes",
        Path.home() / "Downloads" / "lut-archive-64-luts",
    ]
    for p in candidates:
        if p.is_dir() and _discover_cubes(p):
            return p
    return None


def _parse_metrics(log_text: str) -> list[dict]:
    rows = []
    # The vendor formats both numbers with width 2, so counts below 10 print
    # "[ 1/ 5]" (with a space after the slash) and "[ 1/64]" without one.
    pat = re.compile(r"\[\s*(\d+)\s*/\s*\d+\].*?\s+-> dE00=([0-9.]+) OKLab=([0-9.]+) skin=([0-9.]+)")
    for m in pat.finditer(log_text):
        rows.append({"index": int(m.group(1)), "de00": float(m.group(2)),
                     "oklab": float(m.group(3)), "skin": float(m.group(4))})
    return rows


_SUMMARY_METRIC_RE = re.compile(
    r"dE00=([0-9.]+) \(p95=[0-9.]+, skin=([0-9.]+), gray=[0-9.]+\) \| OKLab=([0-9.]+) sat=")


def _parse_single_metrics(log_text: str) -> dict | None:
    """Metrics from a one-cube vendor run.

    Single-cube mode does not print the batch progress line; it only prints the
    summary line " - id | name | flags=... | dE00=... (p95=..., skin=...,
    gray=...) | OKLab=... sat=...".  The first form is tried anyway so both
    output styles work.
    """
    rows = _parse_metrics(log_text)
    if rows:
        return rows[0]
    m = _SUMMARY_METRIC_RE.search(log_text)
    if not m:
        return None
    return {"index": 1, "de00": float(m.group(1)),
            "oklab": float(m.group(3)), "skin": float(m.group(2))}


# --------------------------------------------------------------------------
# Calling the vendored converter
# --------------------------------------------------------------------------

def _vendor_look_identity(cube_path: Path, used_ids: set[str], index: int) -> tuple[str, str]:
    """Mirror vendor make_look_id_and_name() (cube_to_zplook.py 2026-12-23).

    One-process-per-cube conversion has no shared `used_ids`, so the wrapper
    must allocate the same global IDs a batch run would.  The unit tests compare
    this against the vendor batch output byte for byte, including duplicates.
    Keep this in sync when the vendored converter is updated.
    """
    stem = cube_path.stem
    clean_name = "".join(ch for ch in stem.strip() if ord(ch) >= 0x20)
    if not clean_name:
        clean_name = f"LUT-{index:02d}"
    slug = re.sub(r"[^a-z0-9]+", "-", stem.lower()).strip("-")
    if not slug:
        slug = f"cube-{index:02d}"
    base_id = slug[:27].rstrip("-") or f"cube-{index:02d}"
    cand = base_id
    suffix = 2
    while cand in used_ids:
        cand = f"{base_id[:26]}-{suffix}"
        suffix += 1
    used_ids.add(cand)
    return cand, clean_name


def _child_env() -> dict[str, str]:
    env = os.environ.copy()
    env["PYTHONUTF8"] = "1"
    env["PYTHONIOENCODING"] = "utf-8"
    # The fits are small numpy problems.  OpenBLAS' default thread pool made a
    # 4-cube batch take 10.2 s instead of 6.0 s on the development machine.
    # Respect explicit user overrides; these variables only affect our child.
    env.setdefault("OPENBLAS_NUM_THREADS", "1")
    env.setdefault("OMP_NUM_THREADS", "1")
    env.setdefault("MKL_NUM_THREADS", "1")
    return env


def _vendor_common_cmd(args: argparse.Namespace) -> list[str]:
    cmd = [sys.executable, "-u", str(VENDOR), "--source", args.source,
           "--iters", str(args.iters), "--no-sync-sd"]
    if args.abs_matrix:
        cmd.append("--abs-matrix")
    return cmd


def _run_one_vendor(cmd: list[str], env: dict[str, str]) -> tuple[int, str, float]:
    t0 = time.perf_counter()
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, encoding="utf-8", errors="replace",
                          env=env, cwd=str(ROOT))
    return proc.returncode, proc.stdout or "", time.perf_counter() - t0


def _run_vendor_batch(inp: Path, raw_path: Path, args: argparse.Namespace,
                      env: dict[str, str], log_path: Path) -> tuple[int, str, float]:
    cmd = _vendor_common_cmd(args) + ["-o", str(raw_path),
                                      "--dir" if inp.is_dir() else "--cube", str(inp)]
    t0 = time.perf_counter()
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, encoding="utf-8", errors="replace",
                            env=env, cwd=str(ROOT))
    chunks: list[str] = []
    with log_path.open("w", encoding="utf-8") as log:
        assert proc.stdout is not None
        for line in proc.stdout:
            print(line, end="", flush=True)
            log.write(line)
            chunks.append(line)
        proc.stdout.close()
    rc = proc.wait()
    return rc, "".join(chunks), time.perf_counter() - t0


def _run_vendor_parallel(cubes: list[Path], rels: list[str], raw_dir: Path,
                         args: argparse.Namespace, env: dict[str, str],
                         jobs: int) -> tuple[bytes | None, list[dict | None] | None, str, float, str]:
    raw_dir.mkdir(parents=True, exist_ok=True)
    used_ids: set[str] = set()
    jobs_info = []
    for i, cp in enumerate(cubes, 1):
        look_id, look_name = _vendor_look_identity(cp, used_ids, i)
        jobs_info.append((i, cp, look_id, look_name, raw_dir / f"cube-{i:03d}.zplook"))
    base = _vendor_common_cmd(args)
    total = len(jobs_info)
    logs = [""] * total
    rcs = [1] * total
    t0 = time.perf_counter()
    done = 0
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = {}
        for i, cp, look_id, look_name, out in jobs_info:
            cmd = base + [f"--out={out}", f"--cube={cp}", f"--id={look_id}", f"--name={look_name}"]
            futures[pool.submit(_run_one_vendor, cmd, env)] = i - 1
        for fut in as_completed(futures):
            k = futures[fut]
            try:
                rc, text, dt = fut.result()
            except Exception as exc:  # e.g. the worker process could not start
                rc, text, dt = 1, f"[X] failed to start vendor process: {exc!r}\n", 0.0
            rcs[k] = rc
            logs[k] = text
            done += 1
            metric = _parse_single_metrics(text)
            extra = f"  dE00={metric['de00']:.2f}" if metric else ""
            print(f"  [{done:2d}/{total:2d}] {rels[k]}{extra}  ({dt:.1f}s)", flush=True)
    wall = time.perf_counter() - t0

    log_text = "".join(f"===== [{k + 1:02d}/{total}] {rels[k]} =====\n{logs[k]}"
                       for k in range(total))
    failures = [k for k, info in enumerate(jobs_info)
                if rcs[k] != 0 or not info[4].is_file()]
    if failures:
        lines = [f"转换失败：{len(failures)}/{total} 个 cube 没有生成结果。"]
        for k in failures[:3]:
            tail = "\n".join(logs[k].strip().splitlines()[-4:])
            lines.append(f"  - [{k + 1:02d}] {rels[k]} (exit {rcs[k]})\n    {tail}")
        if len(failures) > 3:
            lines.append(f"  ... 其余 {len(failures) - 3} 个见日志")
        return None, None, log_text, wall, "\n".join(lines)

    try:
        entry_blobs = []
        metrics: list[dict | None] = []
        for k, info in enumerate(jobs_info):
            blob = info[4].read_bytes()
            entries = _check_zpl(blob)
            if len(entries) != 1:
                raise ConversionError(f"第 {k + 1} 个进程生成了 {len(entries)} 条记录（应为 1 条）")
            entry_blobs.append(blob[ZPL_HEADER:ZPL_HEADER + ZPL_ENTRY])
            metrics.append(_parse_single_metrics(logs[k]))
        merged = bytearray(ZPL_MAGIC)
        merged += struct.pack("<IIII", 1, total, ZPL_ENTRY, 0)
        merged += b"".join(entry_blobs)
        merged += struct.pack("<I", crc32(merged))
        _check_zpl(merged)
    except (ConversionError, OSError) as exc:
        return None, None, log_text, wall, f"合并并行转换结果失败：{exc}"
    return bytes(merged), metrics, log_text, wall, ""


def _run_vendor(cubes: list[Path], inp: Path, rels: list[str], raw_path: Path,
                args: argparse.Namespace, env: dict[str, str], jobs: int,
                log_path: Path) -> tuple[bytes | None, list[dict | None] | None, str, float, str]:
    """Return (zpl bytes, metrics by look index, log, seconds, error text)."""
    if jobs <= 1:
        rc, log_text, elapsed = _run_vendor_batch(inp, raw_path, args, env, log_path)
        if rc != 0 or not raw_path.is_file():
            return None, None, log_text, elapsed, f"转换器失败（exit {rc}）"
        try:
            zpl = raw_path.read_bytes()
            if len(_check_zpl(zpl)) != len(cubes):
                raise ConversionError(f"转换器返回的 look 数不是 {len(cubes)}")
        except ConversionError as exc:
            return None, None, log_text, elapsed, str(exc)
        if len(cubes) == 1:
            # --dir prints the "[ 1/ 1] ... -> dE00=" progress line, but
            # --cube (single-file input) only prints the summary line.
            metrics = [_parse_single_metrics(log_text)]
        else:
            rows = {m["index"]: m for m in _parse_metrics(log_text)}
            metrics = [rows.get(i) for i in range(1, len(cubes) + 1)]
        return zpl, metrics, log_text, elapsed, ""

    zpl, metrics, log_text, elapsed, error = _run_vendor_parallel(
        cubes, rels, raw_path.parent / "workers", args, env, jobs)
    log_path.write_text(log_text, encoding="utf-8")
    if zpl is not None:
        raw_path.write_bytes(zpl)
    return zpl, metrics, log_text, elapsed, error


# --------------------------------------------------------------------------
# Output
# --------------------------------------------------------------------------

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
   本 ZIP 只包含这一个包；输出目录里的 .zplook 只是中间格式，不要放进 SD。
3. 插卡开机并加载扩展菜单，进入：MENU -> 第7大类 -> 第3页 LUT。
4. 点“刷新 SD 卡 LUT 包”，选这个包，再在“自定义 LUT 风格”里选预设。

说明：
- 这是离线模型近似转换，不是索尼官方 LUT。A7R3A 的颜色没有做过端到端标定，
  机内效果应与原 .cube 接近但不保证逐像素相同，请在相机上实际确认。
- 源 .cube 的许可如果带有限制（例如本归档的 MITNC-1.0），转换后的文件仅建议
  本地私人使用，不要公开再分发或提交到仓库。

由 tools\\convert_cube_luts.py 生成。
""", encoding="utf-8")


def _validate_pack_name(raw: str) -> str:
    name = raw[:-4] if raw.lower().endswith(".bin") else raw
    if not name or any(ch in name for ch in '/\\:*?"<>|'):
        raise ConversionError("包名不合法（不能包含路径字符）")
    if name != name.strip() or name.endswith("."):
        raise ConversionError("包名首尾不能有空格，且不能以点结尾（Windows 文件名限制）")
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in name):
        raise ConversionError("包名不能包含控制字符")
    stem = name.split(".", 1)[0].upper()
    if stem in {"CON", "PRN", "AUX", "NUL"} or re.fullmatch(r"(COM|LPT)[1-9]", stem):
        raise ConversionError("包名是 Windows 保留设备名，请换一个")
    if len(name.encode("utf-8")) > 31:
        raise ConversionError("包名过长：相机菜单最多 31 个 UTF-8 字节")
    return name


def _make_stage_dir(out_dir: Path) -> Path:
    """Create the private staging folder.

    Not tempfile.mkdtemp(): on Windows its 0700 ACL made the staged files
    unwritable for restricted/sandboxed servers.  A collateral hidden folder
    created with the normal inherited ACL is both readable and removable.
    """
    for _ in range(20):
        cand = out_dir / f".lut-staging-{os.getpid()}-{time.time_ns()}"
        try:
            cand.mkdir()
            return cand
        except FileExistsError:
            continue
    raise OSError("无法创建临时输出目录")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="把 .cube 文件夹一键转成 A7R3A 相机可用的 LUT .bin（ZVLOOK01）")
    ap.add_argument("input", nargs="?", type=Path,
                    help=".cube 文件或包含 .cube 的文件夹（默认自动找 lut_cubes 或 Downloads 归档）")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT, help=f"输出目录（默认 {DEFAULT_OUT}）")
    ap.add_argument("--name", default=None, help="输出包名（默认 A7R3-lut-pack-<数量>）")
    ap.add_argument("--iters", type=int, default=3, help="OKLab 拟合轮数（默认 3；1 更快但精度低些）")
    ap.add_argument("--jobs", type=int, default=0,
                    help=f"并行转换进程数（默认 0 = 自动：min({AUTO_JOBS_CAP}, CPU 数, cube 数)；1 = 单进程批量）")
    ap.add_argument("--source", choices=("std",), default="std",
                    help="cube 输入空间；当前 A7R3A 只接受 std（sRGB/Rec.709）")
    ap.add_argument("--abs-matrix", action="store_true", help="使用绝对矩阵（默认是相对矩阵，推荐默认）")
    args = ap.parse_args(argv)

    if args.iters < 1:
        print("[X] --iters 必须是 >= 1 的整数", file=sys.stderr)
        return 2
    if args.jobs < 0:
        print("[X] --jobs 必须是 >= 0 的整数（0 = 自动）", file=sys.stderr)
        return 2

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
        cubes = _discover_cubes(inp)
        if not cubes:
            print(f"[X] 在 {inp} 里没有找到 .cube 文件", file=sys.stderr)
            return 2
    elif inp.is_file() and inp.suffix.lower() == ".cube":
        cubes = [inp]
    else:
        print("[X] 输入必须是 .cube 文件或其所在文件夹", file=sys.stderr)
        return 2
    count = len(cubes)
    if count > MAX_LOOKS:
        print(f"[X] 发现 {count} 个 .cube，但相机单次最多显示 {MAX_LOOKS} 个 look。", file=sys.stderr)
        print("    请删减到 64 个以内，或分批转换。", file=sys.stderr)
        return 3
    if inp.is_dir():
        rels = [p.relative_to(inp).as_posix() for p in cubes]
    else:
        rels = [inp.name]

    try:
        name = _validate_pack_name(args.name or f"A7R3-lut-pack-{count}")
    except ConversionError as exc:
        print(f"[X] {exc}", file=sys.stderr)
        return 2

    jobs = args.jobs if args.jobs > 0 else min(AUTO_JOBS_CAP, os.cpu_count() or 1, count)
    jobs = max(1, min(jobs, count))

    out_dir = args.out.expanduser().resolve()
    sd_lut = out_dir / "LUT"
    try:
        out_dir.mkdir(parents=True, exist_ok=True)
        stage_dir = _make_stage_dir(out_dir)
    except OSError as exc:
        print(f"[X] 无法写入输出目录 {out_dir}：{exc}", file=sys.stderr)
        return 6

    t_start = time.perf_counter()
    try:
        raw_stage = stage_dir / f"{name}.zplook"
        log_path = out_dir / "convert.log"
        print("[*] 找到", count, "个 .cube：", inp)
        print(f"[*] 开始转换（{'单进程批量' if jobs == 1 else f'{jobs} 个进程并行'}）...", flush=True)
        env = _child_env()
        zpl, metrics, _log_text, elapsed, error = _run_vendor(
            cubes, inp, rels, raw_stage, args, env, jobs, log_path)
        if zpl is None:
            print(f"[X] {error}", file=sys.stderr)
            print(f"    完整日志：{log_path}", file=sys.stderr)
            return 4
        assert metrics is not None

        blob = bytearray(zpl)
        names = _read_looks_json(inp)
        patched = _patch_display_names(blob, names)
        if len(patched) != count:
            raise ConversionError(f"转换后的 look 数 {len(patched)} 与输入 {count} 不一致")
        raw_stage.write_bytes(blob)  # named intermediate .zplook, kept outside LUT/
        zvl = _make_zvl(blob)
        final = _validate_zvl(zvl)
        if len(final) != count:
            raise ConversionError(f"转码后的 look 数 {len(final)} 与输入 {count} 不一致")
        digest = hashlib.sha256(zvl).hexdigest()

        bin_stage = stage_dir / "LUT" / f"{name}.bin"
        bin_stage.parent.mkdir(parents=True, exist_ok=True)
        bin_stage.write_bytes(zvl)

        looks = []
        for e, rel, metric in zip(final, rels, metrics):
            row = {"id": e["id"], "name": e["name"], "cube": rel}
            if metric:
                row.update({k: v for k, v in metric.items() if k != "index"})
            looks.append(row)
        manifest = {
            "generator": "tools/convert_cube_luts.py",
            "generator_version": GENERATOR_VERSION,
            "source_dir": str(inp),
            "converter": "lniaen/a7r3-ram-extension-menu tools/cube_to_zplook.py (GPL-3.0)",
            "source": args.source, "iters": args.iters, "matrix_relative": not args.abs_matrix,
            "name": name, "count": len(final), "bytes": len(zvl), "sha256": digest,
            "looks": looks,
        }
        manifest_stage = stage_dir / f"{name}.manifest.json"
        manifest_stage.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")

        readme_stage = stage_dir / "README-SD.txt"
        _write_readme(readme_stage, name, count, digest)
        zip_stage = stage_dir / f"{name}-sdcard.zip"
        with zipfile.ZipFile(zip_stage, "w", zipfile.ZIP_DEFLATED) as z:
            z.write(bin_stage, f"LUT/{name}.bin")
            z.write(readme_stage, "README-SD.txt")

        # Commit only after every artifact passed validation: same-volume
        # os.replace() so an interrupted/failed run leaves the old good pack.
        sd_lut.mkdir(parents=True, exist_ok=True)
        bin_path = sd_lut / f"{name}.bin"
        os.replace(raw_stage, out_dir / f"{name}.zplook")
        os.replace(bin_stage, bin_path)
        os.replace(manifest_stage, out_dir / f"{name}.manifest.json")
        os.replace(readme_stage, out_dir / "README-SD.txt")
        os.replace(zip_stage, out_dir / f"{name}-sdcard.zip")
    except ConversionError as exc:
        print(f"[X] {exc}", file=sys.stderr)
        return 5
    except OSError as exc:
        print(f"[X] 写入输出文件失败：{exc}", file=sys.stderr)
        return 6
    finally:
        shutil.rmtree(stage_dir, ignore_errors=True)

    others = sorted({p.name for pat in ("*.bin", "*.zplook", "*.zpl") for p in sd_lut.glob(pat)}
                    - {bin_path.name})
    if others:
        print(f"[!] 注意：{sd_lut} 里还有其它 LUT 包：{', '.join(others)}")
        print("    相机合并所有包后最多 64 个 look；本 ZIP 只包含本次生成的包。")

    print("\n[OK] 转换完成并已通过相机格式校验")
    print(f"    look 数：{count}")
    print(f"    用时   ：{time.perf_counter() - t_start:.1f} 秒（转换阶段 {elapsed:.1f} 秒）")
    print(f"    SD 文件：{bin_path}")
    print(f"    解压包 ：{out_dir / f'{name}-sdcard.zip'}")
    print(f"    SHA-256：{digest}")
    print("    下一步：把 ZIP 解压到 SD 卡根目录；若卡里已有其它 LUT 包，先移走以免超过 64 个。")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except ConversionError as exc:
        print(f"[X] {exc}", file=sys.stderr)
        raise SystemExit(5)
