#!/usr/bin/env python3
"""A7R3A-only, read-only full backup of /dev/nflasha10 (R1 prerequisite).

Scope and boundaries
--------------------
* The only camera operation implemented here is READING ``/dev/nflasha10``.
  There is no write/erase/restore implementation, no flash-writing command,
  and no call into any upload/injection tool.  The small ARM helper is copied
  to ``/tmp_bt`` (the existing pure-RAM tmpfs) and is only ever opened
  read-only on the target partition.
* The target is pinned to the A7R3A layout: ``/proc/partitions`` must contain
  exactly one ``nflasha10`` entry with ``12288`` 1K-blocks (= 12 MiB =
  12582912 bytes) and ``/dev/nflasha10`` must be a block device.  The size is
  read from the camera BEFORE the helper is uploaded or any block is read.
  Any other size, name, or a non-tmpfs ``/tmp_bt`` aborts the run.
* The camera's authoritative CameraInfo model query is not available on an
  already-active Senser (Service Mode) terminal.  This tool uses the same
  Service Terminal path as ``build/readonly_cmd.py`` and therefore requires
  the operator's explicit ``--confirm-a7r3a`` acknowledgement.  It records
  that live model verification was NOT possible in this session.

Offline commands (never touch the camera)
-----------------------------------------
  python -B tools/nf10_backup_a7r3a.py --self-test
  python -B tools/nf10_backup_a7r3a.py --verify DIR/primary/nflasha10.bin
  python -B tools/nf10_backup_a7r3a.py --build-helper
  python -B tools/nf10_backup_a7r3a.py --restore-plan DIR/primary/nflasha10.bin

After the user separately approves the R1 read-only camera connection:
  python -B tools/nf10_backup_a7r3a.py --backup NEW_DIR --confirm-a7r3a
  python -B tools/nf10_backup_a7r3a.py --smoke-a7r3a --confirm-a7r3a

Both camera commands only accept an already-enumerated ``SonySenserDevice`` (Service Mode).
Before opening the Service Terminal the tool calls ``deploy_ram.getDevice(driver)`` and
rejects anything else (including MSC nodes); it passes ``on_wait=None`` so no driver
rebinding or MSC -> Service Mode auto-switch can happen.  ``--smoke-a7r3a`` is the
same read-only preflight/upload path but only reads block 0 and block 3071, checks
md5 before/after, cleans the tmpfs helper up and writes no local backup image.

``--backup`` writes two independently verified local copies (``primary/`` and
``secondary/``) of the 12 MiB image plus per-block CRC32 manifest, metadata and
SHA256SUMS.  It refuses an existing output directory and never overwrites a
previous backup.  It does not change the camera's flash; the only camera-side
writes are the helper ELF/upload in the pre-existing tmpfs ``/tmp_bt`` and its
cleanup.
"""
from __future__ import annotations

import argparse
import contextlib
import datetime
import glob
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import uuid
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "tools"
SRC = TOOLS / "nf10_dump.c"
BUILD_DIR = ROOT / "build" / "persist-backup"
HELPER_ELF = BUILD_DIR / "nf10_dump_a7r3a.elf"
HELPER_BUILD_JSON = BUILD_DIR / "helper-build.json"

TOOL_VERSION = "1.0"
TARGET_MODEL = "ILCE-7RM3A"
DEV = "/dev/nflasha10"
PART_NAME = "nflasha10"
TARGET_PART_1K_BLOCKS = 12288
DEV_SIZE = 12582912
BLK = 4096
DEV_BLOCKS = DEV_SIZE // BLK  # 3072
REMOTE = "/tmp_bt/nf10h_a7r3a"
MAX_ELF = 8192
PROTO = "NF10A7R3A 1 3072 4096"
HEX_LINES = 16
HEX_LINE_CHARS = 512
MANIFEST_FORMAT = "nf10-a7r3a-backup-manifest-v1"
METADATA_FORMAT = "nf10-a7r3a-backup-metadata-v1"
SET_FORMAT = "nf10-a7r3a-backup-set-v1"
SHA256SUMS_NAME = "SHA256SUMS"
BACKUP_JSON_SHA256_NAME = "backup.json.sha256"
IMAGE_NAME = "nflasha10.bin"
BLOCK_TIMEOUT = 120
MD5_TIMEOUT = 900

# Filled from the actual offline build in build/persist-backup/helper-build.json.
# A rebuilt ELF that does not match is never uploaded.
HELPER_SHA256 = "89777f5cb16257cede46d4e4c7b13bb7570c52544e6aa82ed53a75a114475420"
HELPER_SIZE = 5648


class BackupError(RuntimeError):
    """A safety/integrity check failed; nothing unsafe is attempted."""


class ProtocolError(BackupError):
    """The helper output is missing, malformed, truncated or fails its CRC."""


# ---------------------------------------------------------------------------
# Helper source / ELF static safety checks
# ---------------------------------------------------------------------------

FORBIDDEN_HELPER_TOKENS = (
    "O_WRONLY", "O_RDWR", "O_CREAT", "O_TRUNC", "O_APPEND", "O_DIRECT", "O_SYNC",
    "openat", "creat", "unlink", "unlinkat", "rename", "renameat", "mkdir", "rmdir",
    "truncate", "ftruncate", "chmod", "fchmod", "chown", "mount", "umount",
    "ioctl", "mmap", "execve", "system", "popen", "fork", "clone", "writev",
    "pwrite", "pwritev", "sendfile", "copy_file_range", "fallocate", "fsync",
    "fdatasync",
)
ALLOWED_HELPER_SYSCALLS = {"NR_EXIT": 1, "NR_READ": 3, "NR_WRITE": 4, "NR_OPEN": 5,
                           "NR_CLOSE": 6, "NR_LSEEK": 19}


def strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def assert_helper_source_readonly(text: str) -> dict:
    """Static assertions on nf10_dump.c.  Raises BackupError on any violation."""
    code = strip_c_comments(text)
    found = [tok for tok in FORBIDDEN_HELPER_TOKENS if re.search(r"\b" + re.escape(tok) + r"\b", code)]
    if found:
        raise BackupError(f"helper source contains forbidden write-capable tokens: {found}")
    if re.search(r"\bO_[A-Z0-9_]+\b", code):
        raise BackupError("helper source references an open(2) flag macro; read-only open uses literal 0")
    defs = dict((m.group(1), int(m.group(2)))
                for m in re.finditer(r"^\s*#\s*define\s+(NR_[A-Z_]+)\s+(\d+)\s*$", code, re.M))
    if defs != ALLOWED_HELPER_SYSCALLS:
        raise BackupError(f"helper syscall numbers changed: {defs!r}")
    if len(re.findall(r"\bsvc\s+#0\b", code)) != 2:
        raise BackupError("expected exactly two svc #0 sites (sc3 wrapper + _start exit)")
    # NR_OPEN may only be used once, on the fixed device path, with flags literal 0.
    open_lines = [ln.strip() for ln in code.splitlines()
                  if "NR_OPEN" in ln and not ln.lstrip().startswith("#define")]
    if len(open_lines) != 1 or not re.search(
            r"sc3\(NR_OPEN,\s*\(long\)NF_DEV_PATH,\s*0\s*,", open_lines[0]):
        raise BackupError(f"helper open site is not fixed read-only: {open_lines!r}")
    write_lines = [ln.strip() for ln in code.splitlines()
                   if "NR_WRITE" in ln and not ln.lstrip().startswith("#define")]
    if len(write_lines) != 1 or not re.search(r"sc3\(NR_WRITE,\s*1\s*,", write_lines[0]):
        raise BackupError(f"helper write site is not stdout-only: {write_lines!r}")
    m = re.search(r"^\s*#\s*define\s+NF_WRITE_MAX\s+(\d+)u?\s*$", code, re.M)
    if not m or int(m.group(1)) != 513 or "want > NF_WRITE_MAX" not in code:
        raise BackupError("helper stdout write cap is not the required 513 bytes")
    if not re.search(r'#\s*define\s+NF_DEV_PATH\s+"/dev/nflasha10"', code):
        raise BackupError("helper device path changed")
    if not re.search(r'#\s*define\s+NF_PROTO\s+"' + re.escape(PROTO) + r'\\n"', code):
        raise BackupError("helper protocol/geometry tag changed")
    return {"nr": dict(defs), "write_max": 513, "svc_count": 2, "forbidden_found": 0,
            "open_site": open_lines[0], "write_site": write_lines[0]}


def check_elf(data: bytes) -> dict:
    """Check nf10_dump ELF shape: static ARMv7 ELF32 EXEC, one non-writable load without bss."""
    if len(data) == 0 or len(data) > MAX_ELF:
        raise BackupError(f"helper size {len(data)} outside 1..{MAX_ELF} bytes")
    if data[:4] != b"\x7fELF":
        raise BackupError("helper is not an ELF file")
    if data[4] != 1 or data[5] != 1:
        raise BackupError("helper is not ELF32 little-endian")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_type != 2 or e_machine != 40:
        raise BackupError(f"helper is not ARM ET_EXEC: type={e_type} machine={e_machine}")
    e_entry = struct.unpack_from("<I", data, 24)[0]
    phoff = struct.unpack_from("<I", data, 28)[0]
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    loads = []
    for i in range(phnum):
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from(
            "<8I", data, phoff + i * phentsize)
        if p_type in (2, 3):
            raise BackupError("helper must be static (no PT_DYNAMIC / PT_INTERP)")
        if p_type == 1:
            if p_filesz != p_memsz:
                raise BackupError(f"helper PT_LOAD has bss: filesz={p_filesz} memsz={p_memsz}")
            if p_filesz == 0 or p_offset + p_filesz > len(data):
                raise BackupError("helper PT_LOAD is empty or outside the file")
            if not (p_flags & 1):
                raise BackupError("helper PT_LOAD is not executable")
            if p_flags & 2:
                raise BackupError("helper PT_LOAD is writable")
            loads.append({"offset": p_offset, "vaddr": p_vaddr, "filesz": p_filesz,
                          "memsz": p_memsz, "flags": p_flags})
    if len(loads) != 1:
        raise BackupError(f"helper must have exactly one PT_LOAD, got {len(loads)}")
    if not (loads[0]["vaddr"] <= e_entry < loads[0]["vaddr"] + loads[0]["filesz"]):
        raise BackupError("helper entry point is outside its single PT_LOAD")
    # Also reject non-empty writable sections (e.g. .data/.bss) if section headers exist.
    e_shoff = struct.unpack_from("<I", data, 32)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)
    bad_sections = []
    if e_shoff and e_shnum:
        str_off = None
        if e_shnum > e_shstrndx:
            sh = e_shoff + e_shstrndx * e_shentsize
            str_off = struct.unpack_from("<I", data, sh + 16)[0]
        for i in range(e_shnum):
            sh = e_shoff + i * e_shentsize
            sh_name, sh_type, sh_flags = struct.unpack_from("<III", data, sh)
            sh_size = struct.unpack_from("<I", data, sh + 20)[0]
            name = ""
            if str_off is not None:
                end = data.find(b"\0", str_off + sh_name)
                name = data[str_off + sh_name:end].decode("ascii", "replace") if end >= 0 else ""
            if sh_type == 8 and sh_size:  # SHT_NOBITS
                bad_sections.append(name or "<nobits>")
            elif (sh_flags & 1) and sh_size:  # SHF_WRITE
                bad_sections.append(name or "<writable>")
    if bad_sections:
        raise BackupError(f"helper has writable/no-init sections: {bad_sections}")
    for token in (b"/dev/nflasha10", PROTO.encode()):
        if token not in data:
            raise BackupError(f"helper is missing expected embedded token {token!r}")
    return {"e_type": e_type, "e_machine": e_machine, "entry": e_entry, "loads": loads,
            "section_headers_checked": bool(e_shoff and e_shnum)}


# ---------------------------------------------------------------------------
# Offline helper build (host only; output strictly under build/persist-backup)
# ---------------------------------------------------------------------------

LINKER_SCRIPT = """ENTRY(_start)
SECTIONS
{
  . = 0x10000;
  .text : { *(.text._start) *(.text*) *(.rodata*) }
  .bss (NOLOAD) : { *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) *(.ARM.attributes) }
}
"""

_ZIG_CACHE: list = []


def find_zig() -> str | None:
    if _ZIG_CACHE:
        return _ZIG_CACHE[0]
    candidates = []
    for var in ("NF10_ZIG", "ZIG_EXE"):
        value = os.environ.get(var)
        if value:
            candidates.append(value)
    which = shutil.which("zig")
    if which:
        candidates.append(which)
    candidates += [str(ROOT / ".toolchain" / "ziglang" / "zig.exe"),
                   str(ROOT / ".toolchain" / "zig.exe")]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        candidates += glob.glob(str(Path(local) / "uv" / "cache" / "archive-v0" / "*" /
                                     "Lib" / "site-packages" / "ziglang" / "zig.exe"))
    candidates += glob.glob(str(Path.home() / ".cache" / "uv" / "archive-v0" / "*" /
                                 "lib" / "python*" / "site-packages" / "ziglang" / "zig"))
    for c in candidates:
        p = Path(c)
        if p.is_file():
            _ZIG_CACHE.append(str(p))
            return str(p)
    _ZIG_CACHE.append(None)
    return None


def _run(cmd, env=None) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, cwd=str(ROOT), env=env, capture_output=True, text=True,
                          encoding="utf-8", errors="replace")


def build_helper(out_dir: Path | None = None) -> Path:
    """Build the freestanding ARM helper offline.  Output/caches stay in out_dir."""
    out_dir = Path(out_dir if out_dir is not None else BUILD_DIR).resolve()
    build_root = BUILD_DIR.resolve()
    if out_dir != build_root and build_root not in out_dir.parents:
        raise BackupError(f"refusing helper build outside {build_root}: {out_dir}")
    out_dir.mkdir(parents=True, exist_ok=True)
    ld_path = out_dir / "nf10_a7r3a.ld"
    ld_path.write_text(LINKER_SCRIPT, encoding="ascii", newline="\n")
    src_bytes = SRC.read_bytes()
    src_sha = hashlib.sha256(src_bytes).hexdigest()
    out_elf = out_dir / "nf10_dump_a7r3a.elf"
    env = dict(os.environ)

    common = ["-O2", "-std=gnu99", "-Wall", "-Wextra", "-Werror", "-ffreestanding",
              "-fno-builtin", "-fno-stack-protector", "-fno-pic", "-ffunction-sections",
              "-fdata-sections", "-nostdlib", "-static", "-no-pie",
              f"-Wl,-T,{ld_path}", "-Wl,-z,max-page-size=4096", "-Wl,--gc-sections",
              "-Wl,--build-id=none", "-s", "-o", str(out_elf), str(SRC)]
    zig = find_zig()
    compiler = ""
    version = ""
    if zig:
        env["ZIG_GLOBAL_CACHE_DIR"] = str(out_dir / "zig-global")
        env["ZIG_LOCAL_CACHE_DIR"] = str(out_dir / "zig-local")
        cmd = [zig, "cc", "-target", "arm-linux-gnueabi", "-mcpu=cortex_a9",
               "-mfloat-abi=soft"] + common
        compiler = "zig cc (ziglang)"
        version = (_run([zig, "version"], env).stdout or "").strip()
    else:
        clang = shutil.which("clang") or shutil.which("clang.exe")
        if not clang:
            raise BackupError("no zig or clang compiler found (set NF10_ZIG/ZIG_EXE or PATH); "
                              "an existing prebuilt helper is still usable if present")
        cmd = [clang, "--target=arm-linux-gnueabi", "-march=armv7-a", "-mfloat-abi=soft",
               "-fuse-ld=lld"] + common
        compiler = "clang"
        version = (_run([clang, "--version"], env).stdout or "").splitlines()[0].strip()
    if not SRC.is_file():
        raise BackupError(f"helper source missing: {SRC}")
    proc = _run(cmd, env)
    if proc.returncode != 0:
        raise BackupError(f"helper build failed (rc={proc.returncode}): "
                          f"{(proc.stderr or proc.stdout)[-2000:]}")
    data = out_elf.read_bytes()
    elf_info = check_elf(data)
    report = {
        "format": "nf10-a7r3a-helper-build-v1",
        "built": True,
        "built_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "compiler": compiler,
        "compiler_version": version,
        "source": "tools/nf10_dump.c",
        "source_sha256": src_sha,
        "linker_script_sha256": hashlib.sha256(LINKER_SCRIPT.encode("ascii")).hexdigest(),
        "command": cmd,
        "output": str(out_elf.relative_to(ROOT)).replace("\\", "/"),
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "md5": hashlib.md5(data).hexdigest(),
        "elf": elf_info,
    }
    (out_dir / HELPER_BUILD_JSON.name).write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    return out_elf


def load_verified_helper() -> tuple[bytes, dict]:
    """Return the pinned helper ELF bytes and info, building it if it is missing."""
    if not HELPER_ELF.is_file():
        print("[build] helper ELF missing; building offline under build/persist-backup ...")
        build_helper(BUILD_DIR)
    data = HELPER_ELF.read_bytes()
    info = check_elf(data)
    sha = hashlib.sha256(data).hexdigest()
    if sha != HELPER_SHA256 or len(data) != HELPER_SIZE:
        raise BackupError(
            f"helper ELF does not match the pinned build: size={len(data)} sha256={sha}; "
            f"expected size={HELPER_SIZE} sha256={HELPER_SHA256}")
    return data, info


def helper_metadata(elf: bytes, elf_info: dict) -> dict:
    meta = {
        "file": str(HELPER_ELF.relative_to(ROOT)).replace("\\", "/"),
        "size": len(elf),
        "sha256": hashlib.sha256(elf).hexdigest(),
        "md5": hashlib.md5(elf).hexdigest(),
        "elf": elf_info,
        "source": "tools/nf10_dump.c",
        "source_sha256": hashlib.sha256(SRC.read_bytes()).hexdigest() if SRC.is_file() else None,
        "remote": REMOTE,
        "upload_scope": "/tmp_bt tmpfs (RAM) only",
    }
    if HELPER_BUILD_JSON.is_file():
        try:
            rep = json.loads(HELPER_BUILD_JSON.read_text(encoding="utf-8"))
            for key in ("built_utc", "compiler", "compiler_version"):
                if key in rep:
                    meta[key] = rep[key]
        except Exception:
            pass
    return meta


# ---------------------------------------------------------------------------
# Helper protocol: block framing / parsing / CRC
# ---------------------------------------------------------------------------

def format_block(blk: int, data: bytes, proto: str = PROTO) -> str:
    """Build the exact helper stdout framing for one block (used by tests/fake camera)."""
    if not (0 <= blk < DEV_BLOCKS):
        raise ValueError(f"block out of range: {blk}")
    if len(data) != BLK:
        raise ValueError(f"block data must be {BLK} bytes, got {len(data)}")
    crc = zlib.crc32(data) & 0xFFFFFFFF
    hx = data.hex()
    lines = [proto, f"BLK {blk}", f"CRC {crc:08x}"]
    lines += [hx[i:i + HEX_LINE_CHARS] for i in range(0, len(hx), HEX_LINE_CHARS)]
    lines.append("END")
    return "\n".join(lines) + "\n"


def parse_block(text: str, blk: int) -> bytes:
    """Strictly parse one helper response.  Rejects wrong block / CRC / truncation."""
    if not isinstance(text, str):
        raise ProtocolError(f"block {blk}: helper output is not text")
    lines = text.replace("\r\n", "\n").replace("\r", "\n").split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    if len(lines) != 20:
        raise ProtocolError(f"block {blk}: truncated or noisy output: expected 20 lines, got {len(lines)}")
    if lines[0] != PROTO:
        raise ProtocolError(f"block {blk}: helper protocol tag missing/wrong: {lines[0][:80]!r}")
    if lines[1] != f"BLK {blk}":
        if lines[1].startswith("BLK "):
            raise ProtocolError(f"block {blk}: wrong block number in helper output: {lines[1]!r}")
        raise ProtocolError(f"block {blk}: BLK header missing: {lines[1]!r}")
    m = re.fullmatch(r"CRC ([0-9a-f]{8})", lines[2])
    if not m:
        raise ProtocolError(f"block {blk}: CRC line missing or malformed: {lines[2]!r}")
    crc_want = int(m.group(1), 16)
    hex_lines = lines[3:19]
    if any(not re.fullmatch(r"[0-9a-f]{512}", h) for h in hex_lines):
        raise ProtocolError(f"block {blk}: malformed/truncated hex data (need {HEX_LINES} lines of "
                            f"{HEX_LINE_CHARS} lowercase hex chars)")
    if lines[19] != "END":
        raise ProtocolError(f"block {blk}: END missing (truncated output)")
    data = bytes.fromhex("".join(hex_lines))
    if len(data) != BLK:
        raise ProtocolError(f"block {blk}: wrong decoded length {len(data)}")
    if (zlib.crc32(data) & 0xFFFFFFFF) != crc_want:
        raise ProtocolError(f"block {blk}: CRC mismatch (got {crc_want:08x})")
    return data


# ---------------------------------------------------------------------------
# Device-size / preflight parsing
# ---------------------------------------------------------------------------

def parse_proc_partitions(text: str) -> dict:
    """Return the single nflasha10 /proc/partitions entry; reject none/duplicates/malformed."""
    hits = []
    for line in text.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        cols = line.split()
        if len(cols) == 4 and cols[3] == PART_NAME:
            try:
                major, minor, blocks = int(cols[0]), int(cols[1]), int(cols[2])
            except ValueError:
                raise BackupError(f"malformed /proc/partitions entry for {PART_NAME}: {line!r}")
            if major < 0 or minor < 0 or blocks <= 0:
                raise BackupError(f"invalid /proc/partitions numbers for {PART_NAME}: {line!r}")
            hits.append({"major": major, "minor": minor, "blocks_1k": blocks, "line": line.strip()})
        elif cols and cols[-1] == PART_NAME:
            raise BackupError(f"malformed /proc/partitions line for {PART_NAME}: {line!r}")
    if len(hits) != 1:
        raise BackupError(f"expected exactly one {PART_NAME} entry in /proc/partitions, got {len(hits)}")
    return hits[0]


def require_target_partition(entry: dict) -> dict:
    """Enforce the A7R3A nflasha10 12288 x 1K = 12 MiB gate.  No other size is allowed."""
    blocks = entry.get("blocks_1k")
    if blocks != TARGET_PART_1K_BLOCKS:
        raise BackupError(
            f"REFUSING: {PART_NAME} is {blocks} 1K-blocks "
            f"({(blocks or 0) * 1024} bytes); this tool only supports the A7R3A 12 MiB layout "
            f"({TARGET_PART_1K_BLOCKS} 1K-blocks = {DEV_SIZE} bytes)")
    if blocks * 1024 != DEV_SIZE or blocks * 1024 // BLK != DEV_BLOCKS:
        raise BackupError("internal A7R3A size constants are inconsistent")
    out = dict(entry)
    out["bytes"] = blocks * 1024
    out["block_size"] = BLK
    out["block_count"] = DEV_BLOCKS
    return out


_BLOCK_NODE_RE = re.compile(
    r"^b[rwxsStT-]{9}[+.]?\s+\d+\s+\S+\s+\S+\s+(\d+)\s*,\s*(\d+)\s+.*\s/dev/nflasha10$")


def parse_block_device_listing(text: str) -> dict:
    """Parse ``ls -l /dev/nflasha10``: must be a block node; return major/minor.

    The A7R3A's real Service Terminal output looks like:
      brwxrwxrwx    1 0        0         252,  10 May 28  2013 /dev/nflasha10
    """
    for line in text.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        line = line.strip()
        m = _BLOCK_NODE_RE.fullmatch(line)
        if m:
            return {"line": line, "major": int(m.group(1)), "minor": int(m.group(2))}
    raise BackupError(f"{DEV} is not shown as a block device with major/minor: {text.strip()[:240]!r}")


def require_device_numbers(entry: dict, node: dict) -> dict:
    """Require /proc/partitions major/minor to equal the /dev node's ls -l numbers."""
    info = {
        "partitions_major": int(entry["major"]),
        "partitions_minor": int(entry["minor"]),
        "ls_major": int(node["major"]),
        "ls_minor": int(node["minor"]),
        "match": True,
    }
    if (info["partitions_major"], info["partitions_minor"]) != (info["ls_major"], info["ls_minor"]):
        raise BackupError(
            "REFUSING: /proc/partitions says nflasha10 is "
            f"{info['partitions_major']}:{info['partitions_minor']} but ls -l /dev/nflasha10 shows "
            f"{info['ls_major']}:{info['ls_minor']} (device-number mismatch)")
    return info


def parse_tmp_bt_tmpfs(text: str) -> str:
    for line in text.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        cols = line.split()
        if len(cols) >= 3 and cols[1] == "/tmp_bt" and cols[2] == "tmpfs":
            return line.strip()
    raise BackupError("/tmp_bt is not a tmpfs mount; refusing to upload anything "
                      "(will not create/mount/remount it in this tool)")


_MD5_DEV_RE = re.compile(r"(?m)^([0-9a-f]{32})\s+/dev/nflasha10\s*$")


def parse_device_md5(text: str) -> str:
    m = _MD5_DEV_RE.search(text.replace("\r\n", "\n").replace("\r", "\n"))
    if not m:
        raise BackupError(f"could not parse md5sum output for {DEV}: {text.strip()[:200]!r}")
    return m.group(1)


# ---------------------------------------------------------------------------
# Camera command allow-list (every logical command must fullmatch one entry)
# ---------------------------------------------------------------------------

_ALLOW = {
    "partitions": re.compile(r"/bin/busybox cat /proc/partitions"),
    "cmdline": re.compile(r"/bin/busybox cat /proc/cmdline"),
    "devnode": re.compile(r"/bin/busybox ls -l /dev/nflasha10"),
    "tmpbt_mount": re.compile(r"/bin/busybox grep ' /tmp_bt ' /proc/mounts"),
    "md5_dev": re.compile(r"/bin/busybox md5sum /dev/nflasha10"),
    "md5_remote": re.compile(r"/bin/busybox md5sum " + re.escape(REMOTE)),
    "md5_check": re.compile(r"if \[ -f " + re.escape(REMOTE) + r" \]; then /bin/busybox md5sum "
                            + re.escape(REMOTE) + r"; fi"),
    "chmod": re.compile(r"/bin/busybox chmod 700 " + re.escape(REMOTE) + r"; echo RC_\$\?"),
    "upload_b64": re.compile(r"echo [A-Za-z0-9+/=]{1,640} \| /bin/busybox base64 -d (?:>|>>) "
                             + re.escape(REMOTE)),
    "run": re.compile(re.escape(REMOTE) + r" (?P<blk>0|[1-9][0-9]{0,3})"),
    "cleanup": re.compile(r"/bin/busybox rm -f " + re.escape(REMOTE) + r"; echo RC_\$\?"),
}


def assert_camera_cmd(cmd: str) -> None:
    for key, rx in _ALLOW.items():
        m = rx.fullmatch(cmd)
        if m:
            if key == "run" and int(m.group("blk")) >= DEV_BLOCKS:
                raise ValueError(f"block out of range: {cmd!r}")
            return
    raise ValueError(f"not in the nf10 read-only backup allow-list: {cmd!r}")


def md5_cmd_for_dev() -> str:
    return f"/bin/busybox md5sum {DEV}"


def cleanup_command() -> str:
    return f"/bin/busybox rm -f {REMOTE}; echo RC_$?"


def parse_trailing_rc(text: object, marker: str = "RC_") -> int | None:
    """Parse only a marker that is the final token, like deploy_ram.parse_trailing_rc."""
    if not isinstance(text, str):
        return None
    m = re.search(rf"(?:^|\s){re.escape(marker)}(\d+)\s*$", text.strip())
    return int(m.group(1)) if m else None


def cleanup_remote(sh) -> dict:
    """Remove only the fixed /tmp_bt helper path, require RC, report truthfully."""
    cmd = cleanup_command()
    try:
        out = sh(cmd, timeout=30)
        rc = parse_trailing_rc(out, "RC_")
        if rc == 0:
            print(f"[*] removed {REMOTE} from tmpfs (rm rc=0)")
            return {"ok": True, "rc": 0, "command": cmd}
        print(f"[!] cleanup of {REMOTE} FAILED (rm rc={rc!r}): {str(out).strip()[-240:]!r}", file=sys.stderr)
        return {"ok": False, "rc": rc, "command": cmd, "output": str(out).strip()[-240:]}
    except Exception as exc:
        print(f"[!] cleanup of {REMOTE} failed: {type(exc).__name__}: {exc}", file=sys.stderr)
        return {"ok": False, "rc": None, "command": cmd, "error": f"{type(exc).__name__}: {exc}"}


# ---------------------------------------------------------------------------
# Manifest / metadata / local verification
# ---------------------------------------------------------------------------

def _json_bytes(obj) -> bytes:
    return (json.dumps(obj, indent=2, ensure_ascii=False, sort_keys=True) + "\n").encode("utf-8")


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _write_file_durable(path: Path, data: bytes) -> None:
    with open(path, "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())


def _fsync_dir(path: Path) -> None:
    """Flush a directory entry to disk (POSIX fsync; Windows FlushFileBuffers)."""
    p = str(path)
    if os.name == "nt":
        import ctypes
        from ctypes import wintypes
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                    ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        k32.CreateFileW.restype = wintypes.HANDLE
        k32.FlushFileBuffers.argtypes = [wintypes.HANDLE]
        k32.FlushFileBuffers.restype = wintypes.BOOL
        k32.CloseHandle.argtypes = [wintypes.HANDLE]
        k32.CloseHandle.restype = wintypes.BOOL
        invalid = ctypes.c_void_p(-1).value
        handle = None
        for access in (0xC0000000, 0x40000000, 0x80000000):
            handle = k32.CreateFileW(p, access, 0x7, None, 3, 0x02000000, None)
            if handle not in (None, invalid):
                break
        if handle in (None, invalid):
            raise BackupError(f"cannot open directory for fsync: {p} (WinError {ctypes.get_last_error()})")
        try:
            if not k32.FlushFileBuffers(handle):
                raise BackupError(f"FlushFileBuffers failed for directory {p} (WinError {ctypes.get_last_error()})")
        finally:
            k32.CloseHandle(handle)
        return
    fd = os.open(p, os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def block_crcs(image: bytes) -> list[str]:
    if len(image) != DEV_SIZE:
        raise BackupError(f"image is {len(image)} bytes; expected {DEV_SIZE}")
    view = memoryview(image)
    return [f"{zlib.crc32(view[i:i + BLK]) & 0xFFFFFFFF:08x}" for i in range(0, DEV_SIZE, BLK)]


def verify_image(image_path, manifest_path=None, metadata_path=None, *,
                 require_sums: bool = True, _check_set: bool = True) -> dict:
    """Verify image size, per-block CRC32 manifest, md5/sha256 and metadata binding.

    Only reads local files.  Raises BackupError on any mismatch.  SHA256SUMS is
    required unless the caller explicitly sets require_sums=False (CLI
    --allow-no-sum).  If this image lives in a primary/ or secondary/ directory
    with a sibling set-level backup.json, that report is hash-checked too.
    """
    image_path = Path(image_path)
    base = image_path.parent
    manifest_path = Path(manifest_path) if manifest_path else base / "manifest.json"
    metadata_path = Path(metadata_path) if metadata_path else base / "metadata.json"
    for p, what in ((image_path, "image"), (manifest_path, "manifest"), (metadata_path, "metadata")):
        if not p.is_file():
            raise BackupError(f"{what} file missing: {p}")
    meta_raw = metadata_path.read_bytes()
    man_raw = manifest_path.read_bytes()
    try:
        meta = json.loads(meta_raw.decode("utf-8"))
        man = json.loads(man_raw.decode("utf-8"))
    except Exception as exc:
        raise BackupError(f"manifest/metadata is not valid JSON: {exc}")
    if not isinstance(meta, dict) or not isinstance(man, dict):
        raise BackupError("manifest/metadata is not a JSON object")
    if meta.get("format") != METADATA_FORMAT:
        raise BackupError(f"unexpected metadata format: {meta.get('format')!r}")
    if man.get("format") != MANIFEST_FORMAT:
        raise BackupError(f"unexpected manifest format: {man.get('format')!r}")
    manifest_sha = hashlib.sha256(man_raw).hexdigest()
    if meta.get("manifest_sha256") != manifest_sha:
        raise BackupError("metadata.manifest_sha256 does not match manifest.json (tampered manifest?)")
    for holder, label in ((man, "manifest"), (meta, "metadata")):
        if holder.get("block_size") != BLK or holder.get("block_count") != DEV_BLOCKS \
                or holder.get("image_bytes") != DEV_SIZE:
            raise BackupError(f"{label} geometry is not A7R3A 12 MiB: "
                              f"{holder.get('block_size')}/{holder.get('block_count')}/{holder.get('image_bytes')}")
    for key in ("image_md5", "image_sha256"):
        if man.get(key) != meta.get(key):
            raise BackupError(f"{key} differs between manifest and metadata")
    if not (meta.get("device_md5_before") == meta.get("device_md5_after") == meta.get("image_md5")):
        raise BackupError("device md5 before/after/image md5 are not all equal")
    target = meta.get("target") or {}
    if target.get("model") != TARGET_MODEL or target.get("device") != DEV \
            or target.get("partition") != PART_NAME \
            or target.get("partition_1k_blocks") != TARGET_PART_1K_BLOCKS \
            or target.get("partition_bytes") != DEV_SIZE:
        raise BackupError("metadata target is not the pinned ILCE-7RM3A nflasha10 12288-block device")
    blocks = man.get("blocks")
    if not isinstance(blocks, list) or len(blocks) != DEV_BLOCKS:
        raise BackupError(f"manifest must list exactly {DEV_BLOCKS} block CRC32 values")
    if any(not isinstance(c, str) or not re.fullmatch(r"[0-9a-f]{8}", c) for c in blocks):
        raise BackupError("manifest contains malformed CRC32 entries")
    if "blocks" in meta and meta["blocks"] != blocks:
        raise BackupError("metadata block CRC list differs from manifest")
    size = image_path.stat().st_size
    if size != DEV_SIZE:
        raise BackupError(f"wrong image size {size}; expected {DEV_SIZE} bytes (12 MiB); refusing")
    h_md5 = hashlib.md5()
    h_sha = hashlib.sha256()
    verified = 0
    with open(image_path, "rb") as f:
        for i in range(DEV_BLOCKS):
            chunk = f.read(BLK)
            if len(chunk) != BLK:
                raise BackupError(f"image truncated at block {i}")
            if (zlib.crc32(chunk) & 0xFFFFFFFF) != int(blocks[i], 16):
                raise BackupError(f"block {i}: image CRC32 does not match manifest (tampered image)")
            h_md5.update(chunk)
            h_sha.update(chunk)
            verified += 1
        if f.read(1):
            raise BackupError("image has trailing bytes beyond 12 MiB")
    if h_md5.hexdigest() != man["image_md5"]:
        raise BackupError("image md5 does not match manifest")
    if h_sha.hexdigest() != man["image_sha256"]:
        raise BackupError("image sha256 does not match manifest")
    # External checksum file: required by default, must agree when present.
    sums_path = base / SHA256SUMS_NAME
    if sums_path.is_file():
        seen = set()
        for line in sums_path.read_text(encoding="utf-8").replace("\r\n", "\n").splitlines():
            if not line.strip():
                continue
            m = re.fullmatch(r"([0-9a-f]{64})  (.+)", line)
            if not m:
                raise BackupError(f"malformed {SHA256SUMS_NAME} line: {line!r}")
            name = m.group(2)
            if name not in (IMAGE_NAME, "manifest.json", "metadata.json"):
                raise BackupError(f"{SHA256SUMS_NAME} lists unexpected file {name!r}")
            if _sha256_file(base / name) != m.group(1):
                raise BackupError(f"{name} does not match {SHA256SUMS_NAME}")
            seen.add(name)
        if seen != {IMAGE_NAME, "manifest.json", "metadata.json"}:
            raise BackupError(f"{SHA256SUMS_NAME} does not list all backup files: {sorted(seen)}")
    elif require_sums:
        raise BackupError(f"{SHA256SUMS_NAME} missing; refusing by default "
                          f"(use --allow-no-sum / require_sums=False for a weaker local check)")
    report = {
        "ok": True,
        "image": str(image_path),
        "blocks_verified": verified,
        "block_size": BLK,
        "image_bytes": DEV_SIZE,
        "image_md5": h_md5.hexdigest(),
        "image_sha256": h_sha.hexdigest(),
        "manifest_sha256": manifest_sha,
        "metadata_sha256": hashlib.sha256(meta_raw).hexdigest(),
        "target_model": TARGET_MODEL,
    }
    if _check_set and base.name in ("primary", "secondary") and (base.parent / "backup.json").is_file():
        set_report = verify_backup_set(base.parent, require_sums=require_sums)
        if set_report["image_sha256"] != report["image_sha256"]:
            raise BackupError("image does not match the sibling backup.json hash binding")
        report["set_verified"] = True
        report["backup_json_sha256"] = set_report["backup_json_sha256"]
    return report


def verify_backup_set(set_dir, *, require_sums: bool = True) -> dict:
    """Verify the set-level backup.json + backup.json.sha256 hash binding."""
    set_dir = Path(set_dir)
    bp = set_dir / "backup.json"
    if not bp.is_file():
        raise BackupError(f"set-level backup.json missing: {bp}")
    raw = bp.read_bytes()
    try:
        backup = json.loads(raw.decode("utf-8"))
    except Exception as exc:
        raise BackupError(f"backup.json is not valid JSON: {exc}")
    if not isinstance(backup, dict) or backup.get("format") != SET_FORMAT:
        raise BackupError(f"unexpected backup.json format: {backup.get('format') if isinstance(backup, dict) else None!r}")
    sidecar = set_dir / BACKUP_JSON_SHA256_NAME
    if not sidecar.is_file():
        raise BackupError(f"{BACKUP_JSON_SHA256_NAME} missing; backup.json is not hash-bound")
    side_text = sidecar.read_text(encoding="utf-8").replace("\r\n", "\n")
    m = re.fullmatch(r"([0-9a-f]{64})  backup\.json\n?", side_text)
    if not m or m.group(1) != hashlib.sha256(raw).hexdigest():
        raise BackupError(f"{BACKUP_JSON_SHA256_NAME} does not match backup.json")
    if backup.get("image_bytes") != DEV_SIZE or backup.get("block_size") != BLK \
            or backup.get("block_count") != DEV_BLOCKS:
        raise BackupError("backup.json geometry is not A7R3A 12 MiB")
    copies = backup.get("copies")
    if not isinstance(copies, list) or len(copies) != 2:
        raise BackupError("backup.json must list exactly primary and secondary copies")
    names = [c.get("name") if isinstance(c, dict) else None for c in copies]
    if names != ["primary", "secondary"]:
        raise BackupError("backup.json copies are not [primary, secondary]")
    reports = {}
    for copy in copies:
        name = copy["name"]
        copy_dir = set_dir / name
        if copy.get("dir") != name or copy.get("image") != f"{name}/{IMAGE_NAME}" \
                or copy.get("verified") is not True:
            raise BackupError(f"backup.json copy descriptor is malformed for {name}")
        rep = verify_image(copy_dir / IMAGE_NAME, require_sums=require_sums, _check_set=False)
        if copy.get("image_sha256") != rep["image_sha256"]:
            raise BackupError(f"backup.json hash binding mismatch: copies[{name}].image_sha256")
        if copy.get("image_md5") != rep["image_md5"]:
            raise BackupError(f"backup.json hash binding mismatch: copies[{name}].image_md5")
        for field, filename in (("manifest_sha256", "manifest.json"),
                                ("metadata_sha256", "metadata.json"),
                                ("sha256sums_sha256", SHA256SUMS_NAME)):
            if copy.get(field) != _sha256_file(copy_dir / filename):
                raise BackupError(f"backup.json hash binding mismatch: copies[{name}].{field}")
        reports[name] = rep
    if reports["primary"]["image_sha256"] != reports["secondary"]["image_sha256"]:
        raise BackupError("primary/secondary image sha256 differ")
    if backup.get("image_sha256") != reports["primary"]["image_sha256"] \
            or backup.get("image_md5") != reports["primary"]["image_md5"]:
        raise BackupError("backup.json top-level image hashes do not match the copies")
    return {
        "ok": True,
        "set_dir": str(set_dir),
        "backup_json_sha256": hashlib.sha256(raw).hexdigest(),
        "image_sha256": reports["primary"]["image_sha256"],
        "image_md5": reports["primary"]["image_md5"],
        "copies": reports,
    }


def write_backup_set(out_dir, image: bytes, *, device_md5_before: str, device_md5_after: str,
                     preflight: dict, helper: dict, stamp: str | None = None,
                     created_utc: str | None = None) -> dict:
    """Write a verified two-copy backup set atomically (no camera access)."""
    out_dir = Path(out_dir)
    if out_dir.exists():
        raise BackupError(f"output path already exists; refusing to overwrite: {out_dir}")
    image = bytes(image)
    if len(image) != DEV_SIZE:
        raise BackupError(f"wrong image size {len(image)}; expected {DEV_SIZE} (12 MiB); refusing")
    image_md5 = hashlib.md5(image).hexdigest()
    image_sha = hashlib.sha256(image).hexdigest()
    if device_md5_before != device_md5_after:
        raise BackupError("device md5 before != after; not a consistent backup")
    if image_md5 != device_md5_before or image_md5 != device_md5_after:
        raise BackupError("assembled image md5 does not equal the device md5 before/after")
    now = datetime.datetime.now(datetime.timezone.utc)
    stamp = stamp or now.strftime("%Y%m%dT%H%M%SZ")
    created_utc = created_utc or now.strftime("%Y-%m-%dT%H:%M:%SZ")
    crcs = block_crcs(image)
    manifest = {
        "format": MANIFEST_FORMAT,
        "device": DEV,
        "target": {"model": TARGET_MODEL, "partition": PART_NAME,
                   "partition_1k_blocks": TARGET_PART_1K_BLOCKS, "partition_bytes": DEV_SIZE},
        "block_size": BLK,
        "block_count": DEV_BLOCKS,
        "image_bytes": DEV_SIZE,
        "image_md5": image_md5,
        "image_sha256": image_sha,
        "crc32": "per-block IEEE CRC32 (zlib.crc32; same as helper); 8 lowercase hex digits",
        "blocks": crcs,
    }
    manifest_raw = _json_bytes(manifest)
    metadata = {
        "format": METADATA_FORMAT,
        "run_id": stamp,
        "created_utc": created_utc,
        "tool": "tools/nf10_backup_a7r3a.py",
        "tool_version": TOOL_VERSION,
        "purpose": "R1 read-only full raw backup of A7R3A /dev/nflasha10 (12 MiB)",
        "status": "READ-ONLY BACKUP ONLY - NOT authorization to write or restore flash",
        "target": {
            "model": TARGET_MODEL,
            "model_verified_live": False,
            "identity_basis": "operator --confirm-a7r3a; D.getDevice() must be SonySenserDevice "
                              "(MSC rejected, on_wait=None, no auto-switch/driver rebind); strict "
                              "/proc/partitions nflasha10 12288 gate plus /dev/nflasha10 block-node "
                              "major/minor match; no live CameraInfo model query on Senser",
            "device": DEV,
            "partition": PART_NAME,
            "partition_1k_blocks": TARGET_PART_1K_BLOCKS,
            "partition_bytes": DEV_SIZE,
        },
        "preflight": preflight,
        "device_md5_before": device_md5_before,
        "device_md5_after": device_md5_after,
        "image_md5": image_md5,
        "image_sha256": image_sha,
        "image_bytes": DEV_SIZE,
        "block_size": BLK,
        "block_count": DEV_BLOCKS,
        "manifest_sha256": hashlib.sha256(manifest_raw).hexdigest(),
        "helper": helper,
        "restore": {"implemented": False,
                    "note": "This tool has no camera write path. --restore-plan only prints an offline plan."},
    }
    metadata_raw = _json_bytes(metadata)
    sums_raw = "".join(f"{h}  {name}\n" for name, h in (
        (IMAGE_NAME, image_sha), ("manifest.json", hashlib.sha256(manifest_raw).hexdigest()),
        ("metadata.json", hashlib.sha256(metadata_raw).hexdigest()))).encode("ascii")

    out_dir.parent.mkdir(parents=True, exist_ok=True)
    staging = out_dir.parent / (out_dir.name + ".partial")
    if staging.exists():
        raise BackupError(f"staging directory already exists (inspect/remove it first): {staging}")
    try:
        for copy_name in ("primary", "secondary"):
            copy_dir = staging / copy_name
            copy_dir.mkdir(parents=True)
            _write_file_durable(copy_dir / IMAGE_NAME, image)
            _write_file_durable(copy_dir / "manifest.json", manifest_raw)
            _write_file_durable(copy_dir / "metadata.json", metadata_raw)
            _write_file_durable(copy_dir / SHA256SUMS_NAME, sums_raw)
            _fsync_dir(copy_dir)
            if copy_name == "secondary":
                # Copy the already-written primary files byte-for-byte, then verify both again.
                for name in (IMAGE_NAME, "manifest.json", "metadata.json", SHA256SUMS_NAME):
                    src = staging / "primary" / name
                    if src.read_bytes() != (copy_dir / name).read_bytes():
                        raise BackupError(f"secondary copy differs from primary: {name}")
        primary_report = verify_image(staging / "primary" / IMAGE_NAME)
        secondary_report = verify_image(staging / "secondary" / IMAGE_NAME)
        if primary_report["image_sha256"] != secondary_report["image_sha256"]:
            raise BackupError("primary/secondary image sha256 differ")
        copies = []
        for copy_name in ("primary", "secondary"):
            rel = f"{copy_name}/{IMAGE_NAME}"
            copies.append({
                "name": copy_name,
                "dir": copy_name,
                "image": rel,
                "image_sha256": primary_report["image_sha256"],
                "image_md5": primary_report["image_md5"],
                "manifest_sha256": _sha256_file(staging / copy_name / "manifest.json"),
                "metadata_sha256": _sha256_file(staging / copy_name / "metadata.json"),
                "sha256sums_sha256": _sha256_file(staging / copy_name / SHA256SUMS_NAME),
                "verified": True,
            })
        backup = {
            "format": SET_FORMAT,
            "run_id": stamp,
            "status": "READ-ONLY BACKUP ONLY - NOT authorization to write or restore flash",
            "image_bytes": DEV_SIZE,
            "block_size": BLK,
            "block_count": DEV_BLOCKS,
            "image_sha256": image_sha,
            "image_md5": image_md5,
            "copies": copies,
            "note": "Two verified byte-identical copies in this directory. Copy one to a separate "
                    "physical medium/offline location before any future flash write. Restore is not "
                    "implemented by this tool.",
        }
        backup_raw = _json_bytes(backup)
        _write_file_durable(staging / "backup.json", backup_raw)
        backup_json_sha = hashlib.sha256(backup_raw).hexdigest()
        _write_file_durable(staging / BACKUP_JSON_SHA256_NAME,
                            f"{backup_json_sha}  backup.json\n".encode("ascii"))
        _fsync_dir(staging)
        _fsync_dir(out_dir.parent)
        set_report = verify_backup_set(staging)
        if set_report["backup_json_sha256"] != backup_json_sha:
            raise BackupError("backup.json hash changed during staging verification")
        staging.rename(out_dir)
        _fsync_dir(out_dir.parent)
    except BaseException:
        shutil.rmtree(staging, ignore_errors=True)
        raise
    return {
        "ok": True,
        "out_dir": str(out_dir),
        "image_sha256": image_sha,
        "image_md5": image_md5,
        "image_bytes": DEV_SIZE,
        "blocks": DEV_BLOCKS,
        "primary_verified": True,
        "secondary_verified": True,
        "backup_json": str(out_dir / "backup.json"),
        "backup_json_sha256": backup_json_sha,
        "set_verified": True,
    }


def restore_plan_text(report: dict) -> str:
    """Offline plan text only.  There is no camera write code in this module."""
    lines = [
        "RESTORE PLAN ONLY - NOT EXECUTED. This tool contains NO camera write/restore path.",
        f"Verified local image: {report['image']}",
        f"  size={report['image_bytes']} bytes  sha256={report['image_sha256']}  md5={report['image_md5']}",
        f"  verified blocks={report['blocks_verified']} x {report['block_size']} bytes (CRC32 + md5 + sha256)",
        "Preconditions (not granted by this plan output):",
        "  1. Keep two offline copies on independent media; verify both again before any write.",
        "  2. Re-confirm on a fresh read-only session that the camera is the same A7R3A fw1.00 and that",
        "     /proc/partitions still shows nflasha10 12288 (12 MiB), and take a fresh verification backup.",
        "  3. Obtain separate, explicit user authorization for writing nflasha10 (this backup does not grant it).",
        "  4. Use a separately reviewed and validated A7R3A write/restore path. None is implemented or",
        "     validated by this tool; do not substitute busybox dd, remount, or ad-hoc flash commands.",
        "  5. Define post-write verification and a tested recovery path before writing anything.",
        "No camera was contacted and no write command was run to produce this text.",
    ]
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# Live read-only path (only reached by --backup --confirm-a7r3a)
# ---------------------------------------------------------------------------

def _device_md5(sh) -> str:
    return parse_device_md5(sh(md5_cmd_for_dev(), timeout=MD5_TIMEOUT))


def _require_senser_node(D, driver) -> tuple[object, str]:
    """D.getDevice() precheck: accept only SonySenserDevice (never MSC/other)."""
    getter = getattr(D, "getDevice", None)
    senser_cls = getattr(D, "SonySenserDevice", None)
    if not callable(getter) or not isinstance(senser_cls, type):
        raise BackupError("deploy_ram lacks getDevice/SonySenserDevice; refusing camera access")
    dev = getter(driver)
    if dev is None:
        raise BackupError("No Sony device found; refusing camera access")
    kind = type(dev).__name__
    if not isinstance(dev, senser_cls):
        raise BackupError(
            f"REFUSING: live device kind {kind} is not SonySenserDevice. This tool only accepts a Sony "
            "Service Mode (Senser) node and never auto-switches from MSC or rebinds host drivers; "
            "put the camera into Service Mode via an explicitly approved flow first")
    print(f"[*] live device kind: {kind} (SonySenserDevice-only gate passed; no MSC auto-switch, no driver rebind)")
    return dev, kind


def _open_senser_terminal(D, R, driver) -> tuple[object, str]:
    """Open/authenticate the already-Senser node with on_wait=None (no driver rebind)."""
    dev = R._open_terminal(D, driver, False, None, require_model=False)
    senser_cls = getattr(D, "SonySenserDevice", None)
    if not isinstance(senser_cls, type) or not isinstance(dev, senser_cls):
        raise BackupError(f"REFUSING: _open_terminal returned non-Senser device kind {type(dev).__name__}")
    return dev, type(dev).__name__


def _read_preflight(sh, device_kind: str) -> dict:
    print("[*] preflight: reading /proc/partitions (read-only)")
    partitions_text = sh("/bin/busybox cat /proc/partitions", timeout=30)
    entry = require_target_partition(parse_proc_partitions(partitions_text))
    print(f"[*] preflight: nflasha10 {entry['blocks_1k']} 1K-blocks = {entry['bytes']} bytes (A7R3A 12 MiB)")
    node = parse_block_device_listing(sh("/bin/busybox ls -l /dev/nflasha10", timeout=30))
    numbers = require_device_numbers(entry, node)
    print(f"[*] preflight: /dev/nflasha10 block node {node['major']}:{node['minor']} matches /proc/partitions")
    mounts_text = sh("/bin/busybox grep ' /tmp_bt ' /proc/mounts", timeout=30)
    tmpfs_line = parse_tmp_bt_tmpfs(mounts_text)
    cmdline = sh("/bin/busybox cat /proc/cmdline", timeout=30).strip()
    return {
        "proc_partitions_line": entry["line"],
        "proc_partitions_sha256": hashlib.sha256(partitions_text.encode("utf-8", "replace")).hexdigest(),
        "proc_cmdline": cmdline,
        "device_node_listing": node["line"],
        "device_numbers": numbers,
        "tmpfs_mount_line": tmpfs_line,
        "tmp_bt_mounts_sha256": hashlib.sha256(mounts_text.encode("utf-8", "replace")).hexdigest(),
        "size_gate": {"required_1k_blocks": TARGET_PART_1K_BLOCKS,
                      "observed_1k_blocks": entry["blocks_1k"],
                      "bytes": entry["bytes"], "match": True},
        "live_identity_gate": {
            "only_senser_accepted": True,
            "accepted_device_class": device_kind,
            "msc_accepted": False,
            "auto_switch_to_service_mode": False,
            "driver_rebind_callback": None,
            "model_verified_live": False,
            "basis": "D.getDevice() precheck isinstance(D.SonySenserDevice); "
                     "R._open_terminal(D, driver, False, None, require_model=False); "
                     "no MSC branch and no driver-rebind callback",
        },
    }


def _make_sh(D, dev):
    raw_sh = lambda c, timeout=60: D.shell_command(dev, c, timeout=timeout)

    def sh(cmd, timeout=60):
        assert_camera_cmd(cmd)
        return raw_sh(cmd, timeout)

    return sh


def backup_from_camera(out_dir, *, confirm_a7r3a: bool, stamp: str | None = None) -> dict:
    """Read nflasha10 over an already-Senser service terminal and write two local copies.

    Requires the explicit confirm flag and never writes flash.  The only
    camera-touching functions are this one and smoke_from_camera(); both first
    require D.getDevice(driver) to be a SonySenserDevice and never pass the
    driver-rebinding Senser wait callback.
    """
    if not confirm_a7r3a:
        raise BackupError("refusing to contact the camera without --confirm-a7r3a")
    out_dir = Path(out_dir)
    if out_dir.exists():
        raise BackupError(f"output path already exists; refusing to overwrite: {out_dir}")
    elf, elf_info = load_verified_helper()
    helper_info = helper_metadata(elf, elf_info)
    host = str(ROOT / "host")
    if host not in sys.path:
        sys.path.insert(0, host)
    import deploy_ram as D  # noqa: E402
    import r3a_inject as R  # noqa: E402

    with D.open_usb_drivers() as driver:
        _pre_dev, pre_kind = _require_senser_node(D, driver)
        dev, device_kind = _open_senser_terminal(D, R, driver)
        print(f"[*] terminal ready: live device kind {device_kind} "
              f"(Senser-only; no model query, operator confirmation recorded)")
        sh = _make_sh(D, dev)
        preflight = _read_preflight(sh, device_kind)
        preflight["live_identity_gate"]["precheck_device_class"] = pre_kind
        print("[*] reading device md5 before (busybox md5sum, read-only)")
        md5_before = _device_md5(sh)
        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        upload_attempted = False
        cleanup = None
        try:
            print(f"[*] uploading read-only helper to {REMOTE} (/tmp_bt tmpfs; md5 checked)")
            upload_attempted = True
            D.upload_tmpbt(backend, sh, REMOTE, elf, executable=True)
            blocks = []
            for n in range(DEV_BLOCKS):
                text = sh(f"{REMOTE} {n}", timeout=BLOCK_TIMEOUT)
                blocks.append(parse_block(text, n))
                if n == 0 or (n + 1) % 256 == 0:
                    print(f"[*] read {n + 1}/{DEV_BLOCKS} blocks")
            image = b"".join(blocks)
            print("[*] reading device md5 after (busybox md5sum, read-only)")
            md5_after = _device_md5(sh)
        finally:
            if upload_attempted:
                cleanup = cleanup_remote(sh)
    if cleanup is None or not cleanup.get("ok"):
        raise BackupError(f"helper cleanup from tmpfs failed (rc={cleanup.get('rc') if cleanup else None}); "
                          "aborting without writing a backup")
    preflight["helper_cleanup"] = cleanup
    if md5_before != md5_after:
        raise BackupError("device changed during the read (md5 before != after); no backup written")
    image_md5 = hashlib.md5(image).hexdigest()
    if image_md5 != md5_before:
        raise BackupError("assembled image md5 != device md5; no backup written")
    print("[*] md5 before == after == assembled image; writing two verified local copies")
    result = write_backup_set(out_dir, image, device_md5_before=md5_before, device_md5_after=md5_after,
                              preflight=preflight, helper=helper_info, stamp=stamp)
    result["cleanup"] = cleanup
    return result


def smoke_from_camera(*, confirm_a7r3a: bool) -> dict:
    """Read-only smoke: same Senser gate/preflight/upload; read only blocks 0 and 3071."""
    if not confirm_a7r3a:
        raise BackupError("refusing to contact the camera without --confirm-a7r3a")
    elf, elf_info = load_verified_helper()
    helper_info = helper_metadata(elf, elf_info)
    host = str(ROOT / "host")
    if host not in sys.path:
        sys.path.insert(0, host)
    import deploy_ram as D  # noqa: E402
    import r3a_inject as R  # noqa: E402
    smoke_blocks = (0, DEV_BLOCKS - 1)
    with D.open_usb_drivers() as driver:
        _pre_dev, pre_kind = _require_senser_node(D, driver)
        dev, device_kind = _open_senser_terminal(D, R, driver)
        print(f"[*] terminal ready: live device kind {device_kind} (Senser-only smoke; no local image written)")
        sh = _make_sh(D, dev)
        preflight = _read_preflight(sh, device_kind)
        preflight["live_identity_gate"]["precheck_device_class"] = pre_kind
        print("[*] reading device md5 before (busybox md5sum, read-only)")
        md5_before = _device_md5(sh)
        backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
        upload_attempted = False
        cleanup = None
        block_data = {}
        try:
            upload_attempted = True
            print(f"[*] uploading read-only helper to {REMOTE} (/tmp_bt tmpfs; md5 checked)")
            D.upload_tmpbt(backend, sh, REMOTE, elf, executable=True)
            for n in smoke_blocks:
                block = parse_block(sh(f"{REMOTE} {n}", timeout=BLOCK_TIMEOUT), n)
                block_data[n] = block
                print(f"[*] smoke block {n}: CRC32 verified, sha256={hashlib.sha256(block).hexdigest()}")
            print("[*] reading device md5 after (busybox md5sum, read-only)")
            md5_after = _device_md5(sh)
        finally:
            if upload_attempted:
                cleanup = cleanup_remote(sh)
    if cleanup is None or not cleanup.get("ok"):
        raise BackupError(f"helper cleanup from tmpfs failed (rc={cleanup.get('rc') if cleanup else None}); smoke aborted")
    preflight["helper_cleanup"] = cleanup
    if md5_before != md5_after:
        raise BackupError("device changed during smoke read (md5 before != after); smoke failed")
    return {
        "ok": True,
        "mode": "smoke-a7r3a",
        "device_kind": device_kind,
        "precheck_device_class": pre_kind,
        "blocks_read": list(smoke_blocks),
        "block_crc32": {str(n): f"{zlib.crc32(block_data[n]) & 0xFFFFFFFF:08x}" for n in smoke_blocks},
        "block_sha256": {str(n): hashlib.sha256(block_data[n]).hexdigest() for n in smoke_blocks},
        "device_md5_before": md5_before,
        "device_md5_after": md5_after,
        "md5_equal": True,
        "preflight": preflight,
        "helper": helper_info,
        "cleanup": cleanup,
        "note": "READ-ONLY smoke only; no backup image written; does not authorize flash writes",
    }


# ---------------------------------------------------------------------------
# Built-in offline self-test
# ---------------------------------------------------------------------------

def _selftest_preflight() -> dict:
    return {
        "proc_partitions_line": " 254 10 12288 nflasha10",
        "proc_partitions_sha256": hashlib.sha256(b"selftest synthetic /proc/partitions").hexdigest(),
        "proc_cmdline": "(offline self-test; no camera)",
        "device_node_listing": "brw-rw----    1 root     root     254,  10 Jan  1 00:00 /dev/nflasha10",
        "tmpfs_mount_line": "none /tmp_bt tmpfs rw 0 0",
        "tmp_bt_mounts_sha256": hashlib.sha256(b"selftest synthetic /proc/mounts").hexdigest(),
        "size_gate": {"required_1k_blocks": TARGET_PART_1K_BLOCKS,
                      "observed_1k_blocks": TARGET_PART_1K_BLOCKS, "bytes": DEV_SIZE, "match": True},
    }


@contextlib.contextmanager
def _selftest_tempdir():
    """Plain-mkdir temp dir (avoids tempfile.mkdtemp's restricted ACL on this host)."""
    root = Path(tempfile.gettempdir()) / ("nf10_a7r3a_selftest_" + uuid.uuid4().hex[:12])
    root.mkdir()
    try:
        yield root
    finally:
        shutil.rmtree(root, ignore_errors=True)


def self_test() -> bool:
    """Offline end-to-end self test (no camera, no helper execution)."""
    print("[self-test] helper source static read-only assertions")
    assert_helper_source_readonly(SRC.read_text(encoding="utf-8"))
    helper = {"file": "(self-test synthetic)", "size": 0, "sha256": "0" * 64, "md5": "0" * 32}
    if HELPER_ELF.is_file():
        elf = HELPER_ELF.read_bytes()
        elf_info = check_elf(elf)
        elf_sha = hashlib.sha256(elf).hexdigest()
        if len(elf) != HELPER_SIZE or elf_sha != HELPER_SHA256:
            raise AssertionError(
                f"helper ELF does not match pinned size/sha256: size={len(elf)} sha256={elf_sha}")
        helper = helper_metadata(elf, elf_info)
        print("[self-test] helper ELF matches pinned size/sha256")
    else:
        print("[self-test] helper ELF absent; pin check skipped (run --build-helper)")
    print("[self-test] block framing/parse/CRC/truncation/wrong-block")
    for blk in (0, 1, DEV_BLOCKS - 1):
        data = bytes(((i * 37 + blk * 11 + 5) & 0xFF) for i in range(BLK))
        text = format_block(blk, data)
        if parse_block(text, blk) != data:
            raise AssertionError("valid block round trip failed")
        bad = text.replace(text.split("\n")[3][:1], "0" if text.split("\n")[3][:1] != "0" else "1", 1)
        try:
            parse_block(bad, blk)
            raise AssertionError("CRC corruption was not rejected")
        except ProtocolError:
            pass
        try:
            parse_block(text[:-5], blk)
            raise AssertionError("truncation was not rejected")
        except ProtocolError:
            pass
        other = (blk + 1) % DEV_BLOCKS
        try:
            parse_block(format_block(other, data), blk)
            raise AssertionError("wrong block number was not rejected")
        except ProtocolError:
            pass
    print("[self-test] size gate and partition parsing")
    good = "major minor  #blocks  name\n\n 254        0     131072 nflasha15\n 254       10      12288 nflasha10\n"
    if require_target_partition(parse_proc_partitions(good))["bytes"] != DEV_SIZE:
        raise AssertionError("good partition entry rejected")
    real_node = parse_block_device_listing(
        "brwxrwxrwx    1 0        0         252,  10 May 28  2013 /dev/nflasha10\n")
    real_entry = parse_proc_partitions("major minor  #blocks  name\n\n 252       10      12288 nflasha10\n")
    if require_device_numbers(real_entry, real_node)["match"] is not True:
        raise AssertionError("real A7R3A block-device number match failed")
    for wrong in (12287, 12289, 6144, 24576):
        bad = f"major minor  #blocks  name\n\n 254       10      {wrong} nflasha10\n"
        try:
            require_target_partition(parse_proc_partitions(bad))
            raise AssertionError(f"wrong partition size {wrong} was not rejected")
        except BackupError:
            pass
    print("[self-test] synthetic 12 MiB image: write/verify both copies/tamper")
    unit = hashlib.sha256(b"nf10-a7r3a-offline-selftest").digest()
    image = unit * (DEV_SIZE // len(unit))
    assert len(image) == DEV_SIZE
    md5 = hashlib.md5(image).hexdigest()
    with _selftest_tempdir() as td:
        td = Path(td)
        out = td / "set"
        res = write_backup_set(out, image, device_md5_before=md5, device_md5_after=md5,
                               preflight=_selftest_preflight(), helper=helper, stamp="SELFTEST")
        for cname in ("primary", "secondary"):
            rep = verify_image(out / cname / IMAGE_NAME)
            if rep["image_sha256"] != hashlib.sha256(image).hexdigest():
                raise AssertionError("written copy hash mismatch")
        # tamper image -> must fail
        tam = td / "tamper_image"
        shutil.copytree(out / "primary", tam)
        p = tam / IMAGE_NAME
        b = bytearray(p.read_bytes())
        b[12345] ^= 0xFF
        p.write_bytes(bytes(b))
        try:
            verify_image(p)
            raise AssertionError("tampered image was not rejected")
        except BackupError:
            pass
        # tamper manifest CRC -> metadata binding must fail
        tam2 = td / "tamper_manifest"
        shutil.copytree(out / "primary", tam2)
        mf = json.loads((tam2 / "manifest.json").read_text(encoding="utf-8"))
        mf["blocks"][10] = "00000000" if mf["blocks"][10] != "00000000" else "00000001"
        (tam2 / "manifest.json").write_bytes(_json_bytes(mf))
        try:
            verify_image(tam2 / IMAGE_NAME)
            raise AssertionError("tampered manifest was not rejected")
        except BackupError:
            pass
        # wrong image size -> reject
        tam3 = td / "tamper_size"
        shutil.copytree(out / "primary", tam3)
        (tam3 / IMAGE_NAME).write_bytes(image[:-1])
        try:
            verify_image(tam3 / IMAGE_NAME)
            raise AssertionError("wrong-size image was not rejected")
        except BackupError:
            pass
        # existing output dir -> refuse overwrite
        try:
            write_backup_set(out, image, device_md5_before=md5, device_md5_after=md5,
                             preflight=_selftest_preflight(), helper=helper, stamp="SELFTEST")
            raise AssertionError("existing output dir was overwritten")
        except BackupError:
            pass
    print("[self-test] ALL PASS (no camera contacted)")
    return True


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def _print_results(result: dict) -> None:
    print(f"[ok] backup set: {result['out_dir']}")
    print(f"[ok] image sha256={result['image_sha256']} md5={result['image_md5']} "
          f"bytes={result['image_bytes']} blocks={result['blocks']}")
    print(f"[ok] backup.json sha256={result.get('backup_json_sha256')} (hash-bound by backup.json.sha256)")
    print(f"[ok] primary and secondary copies both verified; helper cleanup rc="
          f"{(result.get('cleanup') or {}).get('rc')}")


def _print_smoke(summary: dict) -> None:
    print("[ok] --smoke-a7r3a PASS (read-only; no backup image written)")
    print(f"     live device kind={summary['device_kind']} (Senser-only gate; MSC rejected)")
    print(f"     partition={summary['preflight']['proc_partitions_line']!r}")
    print(f"     device numbers={summary['preflight']['device_numbers']}")
    print(f"     blocks read={summary['blocks_read']}")
    for n in summary["blocks_read"]:
        print(f"       block {n}: crc32={summary['block_crc32'][str(n)]} "
              f"sha256={summary['block_sha256'][str(n)]}")
    print(f"     device md5 before==after: {summary['device_md5_before']} ({summary['md5_equal']})")
    print(f"     tmpfs helper cleanup rc={summary['cleanup'].get('rc')}")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    group = ap.add_mutually_exclusive_group()
    group.add_argument("--backup", metavar="NEW_DIR",
                       help="read-only camera backup via the Senser service terminal; requires --confirm-a7r3a")
    group.add_argument("--smoke-a7r3a", action="store_true",
                       help="read-only first/last block smoke via the Senser terminal; requires --confirm-a7r3a; writes no image")
    group.add_argument("--verify", metavar="IMAGE",
                       help="verify a local image using sibling manifest.json/metadata.json (no camera)")
    group.add_argument("--restore-plan", metavar="IMAGE",
                       help="verify a local image and print an offline restore plan only (no camera)")
    group.add_argument("--self-test", action="store_true", help="run built-in offline self test (no camera)")
    group.add_argument("--build-helper", action="store_true",
                       help="offline build of tools/nf10_dump.c under build/persist-backup (no camera)")
    ap.add_argument("--confirm-a7r3a", action="store_true",
                    help="operator acknowledgement that this is the A7R3A fw1.00 on the Senser service terminal")
    ap.add_argument("--allow-no-sum", action="store_true",
                    help="with --verify/--restore-plan: allow local verification without SHA256SUMS (weaker)")
    args = ap.parse_args(argv)
    if args.confirm_a7r3a and not (args.backup or args.smoke_a7r3a):
        print("[refused] --confirm-a7r3a is only meaningful together with --backup or --smoke-a7r3a",
              file=sys.stderr)
        return 2
    try:
        if args.build_helper:
            path = build_helper(BUILD_DIR)
            data = path.read_bytes()
            sha = hashlib.sha256(data).hexdigest()
            print(f"[ok] built {path} size={len(data)} sha256={sha} md5={hashlib.md5(data).hexdigest()}")
            if sha != HELPER_SHA256 or len(data) != HELPER_SIZE:
                print(f"[warn] pinned helper is size={HELPER_SIZE} sha256={HELPER_SHA256}; "
                      f"this rebuilt ELF will be refused for --backup until the pin is updated deliberately")
                return 4
            print("[ok] rebuilt helper matches the pinned size/sha256")
            return 0
        if args.verify:
            report = verify_image(args.verify, require_sums=not args.allow_no_sum)
            print(f"[ok] verified {report['image']}")
            print(f"     bytes={report['image_bytes']} blocks={report['blocks_verified']} "
                  f"block_size={report['block_size']}")
            print(f"     md5={report['image_md5']} sha256={report['image_sha256']}")
            print(f"     manifest_sha256={report['manifest_sha256']} metadata_sha256={report['metadata_sha256']}")
            return 0
        if args.restore_plan:
            report = verify_image(args.restore_plan, require_sums=not args.allow_no_sum)
            print(restore_plan_text(report))
            return 0
        if args.self_test:
            return 0 if self_test() else 1
        if args.smoke_a7r3a:
            if not args.confirm_a7r3a:
                print("[refused] --smoke-a7r3a contacts the camera only after separate user approval. "
                      "Re-run with --confirm-a7r3a only after that approval.", file=sys.stderr)
                return 3
            summary = smoke_from_camera(confirm_a7r3a=True)
            _print_smoke(summary)
            return 0
        if args.backup:
            if not args.confirm_a7r3a:
                print("[refused] --backup contacts the camera only after separate user approval. "
                      "Re-run with --confirm-a7r3a only after that approval.", file=sys.stderr)
                return 3
            result = backup_from_camera(args.backup, confirm_a7r3a=True)
            _print_results(result)
            return 0
        ap.print_help()
        print("\nNo action requested; no camera was contacted.")
        return 0
    except (RuntimeError, OSError, TimeoutError, ValueError) as exc:
        print(f"[error] {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
