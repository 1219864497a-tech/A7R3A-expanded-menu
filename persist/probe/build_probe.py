#!/usr/bin/env python3
"""Host-only offline builder for persist/probe (A7R3A Fsys read-only probe).

Builds TWO ARMv7 EABI freestanding artifacts with Zig, never runs either:

  build/persist-loader/a7r3_fsys_probe.elf  static ET_EXEC, fresh-process mode
  build/persist-loader/a7r3_fsys_probe.so   ET_DYN with a constructor, for a
                                            separately approved in-process
                                            (im.elf) dlopen via existing host
                                            tooling only

Usage (offline, no camera, no USB):
    python -B persist/probe/build_probe.py

Writes only under build/persist-loader/ (compiler caches included).  Refuses
to use any network or device access; there is no such code here.
"""
from __future__ import annotations

import datetime
import glob
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PROBE_DIR = Path(__file__).resolve().parent
SRC = PROBE_DIR / "a7r3_fsys_probe.c"
BUILD = ROOT / "build" / "persist-loader"
ELF = BUILD / "a7r3_fsys_probe.elf"
DSO = BUILD / "a7r3_fsys_probe.so"
REPORT = BUILD / "a7r3_fsys_probe_build.json"
LD_SCRIPT = BUILD / "a7r3_fsys_probe.ld"
MAX_ELF = 32768
MAX_DSO = 32768

LINKER_SCRIPT = """ENTRY(_start)
SECTIONS
{
  . = 0x10000;
  .text : { *(.text._start) *(.text*) *(.rodata*) }
  .bss (NOLOAD) : { *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) *(.ARM.attributes) *(.init_array*) *(.fini_array*) }
}
"""


class BuildError(RuntimeError):
    pass


def find_zig() -> str | None:
    cands: list[str] = []
    for var in ("PROBE_ZIG", "ZIG_EXE"):
        if os.environ.get(var):
            cands.append(os.environ[var])
    which = shutil.which("zig")
    if which:
        cands.append(which)
    cands += [str(ROOT / ".toolchain" / "ziglang" / "zig.exe"),
              str(ROOT / ".toolchain" / "zig.exe")]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        cands += glob.glob(str(Path(local) / "uv" / "cache" / "archive-v0" / "*" /
                                     "Lib" / "site-packages" / "ziglang" / "zig.exe"))
    cands += glob.glob(str(Path.home() / ".cache" / "uv" / "archive-v0" / "*" /
                                 "lib" / "python*" / "site-packages" / "ziglang" / "zig"))
    for c in cands:
        try:
            if Path(c).is_file():
                return c
        except OSError:
            pass
    return None


def _run(cmd, env, timeout=600):
    return subprocess.run(cmd, cwd=str(ROOT), env=env, capture_output=True,
                          text=True, errors="replace", timeout=timeout)


# --------------------------------------------------------------------------
# ELF shape checks (pure Python, no execution)
# --------------------------------------------------------------------------
def _sections(data: bytes) -> list[dict]:
    if len(data) < 52:
        return []
    e_shoff = struct.unpack_from("<I", data, 32)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)
    out = []
    if not e_shoff or not e_shnum:
        return out
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        if off + 40 > len(data):
            raise BuildError("truncated section header")
        (sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size,
         sh_link, sh_info, sh_addralign, sh_entsize) = struct.unpack_from("<10I", data, off)
        out.append({"index": i, "name_off": sh_name, "type": sh_type, "flags": sh_flags,
                    "addr": sh_addr, "offset": sh_offset, "size": sh_size,
                    "link": sh_link, "info": sh_info, "entsize": sh_entsize,
                    "name": ""})
    if e_shstrndx < len(out):
        str_off, str_size = out[e_shstrndx]["offset"], out[e_shstrndx]["size"]
        for s in out:
            if s["name_off"] < str_size:
                end = data.find(b"\0", str_off + s["name_off"], str_off + str_size)
                if end >= 0:
                    s["name"] = data[str_off + s["name_off"]:end].decode("ascii", "replace")
    return out


def _phdrs(data: bytes) -> list[dict]:
    phoff = struct.unpack_from("<I", data, 28)[0]
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    out = []
    for i in range(phnum):
        off = phoff + i * phentsize
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = \
            struct.unpack_from("<8I", data, off)
        out.append({"type": p_type, "offset": p_offset, "vaddr": p_vaddr,
                    "paddr": p_paddr, "filesz": p_filesz, "memsz": p_memsz,
                    "flags": p_flags, "align": p_align})
    return out


def _check_ident(data: bytes) -> None:
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1 or data[6] != 1:
        raise BuildError("not a little-endian ELF32 file")


def check_probe_elf(data: bytes) -> dict:
    """Static ARM ET_EXEC, one non-writable PT_LOAD, no bss/data."""
    _check_ident(data)
    if not (0 < len(data) <= MAX_ELF):
        raise BuildError(f"ELF size {len(data)} outside 1..{MAX_ELF}")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_type != 2 or e_machine != 40:
        raise BuildError(f"not ARM ET_EXEC: type={e_type} machine={e_machine}")
    entry = struct.unpack_from("<I", data, 24)[0]
    loads = []
    for p in _phdrs(data):
        if p["type"] in (2, 3):
            raise BuildError("ELF must not have PT_DYNAMIC/PT_INTERP")
        if p["type"] == 1:
            if p["filesz"] != p["memsz"]:
                raise BuildError(f"ELF PT_LOAD has bss: filesz={p['filesz']} memsz={p['memsz']}")
            if p["filesz"] == 0 or p["offset"] + p["filesz"] > len(data):
                raise BuildError("ELF PT_LOAD empty or outside file")
            if not (p["flags"] & 1):
                raise BuildError("ELF PT_LOAD not executable")
            if p["flags"] & 2:
                raise BuildError("ELF PT_LOAD is writable")
            loads.append(p)
    if len(loads) != 1:
        raise BuildError(f"ELF must have exactly one PT_LOAD, got {len(loads)}")
    if not (loads[0]["vaddr"] <= entry < loads[0]["vaddr"] + loads[0]["memsz"]):
        raise BuildError("ELF entry outside its load")
    bad = []
    for s in _sections(data):
        if s["type"] == 8 and s["size"]:            # SHT_NOBITS
            bad.append(s["name"] or "<nobits>")
        elif (s["flags"] & 1) and s["size"]:        # SHF_WRITE
            bad.append(s["name"] or "<writable>")
    if bad:
        raise BuildError(f"ELF has writable/no-init sections: {bad}")
    return {"e_type": e_type, "e_machine": e_machine, "entry": entry, "loads": loads,
            "section_headers": len(_sections(data))}


def check_probe_dso(data: bytes) -> dict:
    """Static ARM ET_DYN: PIC constructor in .init_array, no imports."""
    _check_ident(data)
    if not (0 < len(data) <= MAX_DSO):
        raise BuildError(f"DSO size {len(data)} outside 1..{MAX_DSO}")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_type != 3 or e_machine != 40:
        raise BuildError(f"not ARM ET_DYN: type={e_type} machine={e_machine}")
    ph = _phdrs(data)
    if any(p["type"] == 3 for p in ph):
        raise BuildError("DSO has PT_INTERP")
    dyn = next((p for p in ph if p["type"] == 2), None)
    if dyn is None:
        raise BuildError("DSO has no PT_DYNAMIC")
    tags: dict[int, int] = {}
    off = dyn["offset"]
    while off + 8 <= dyn["offset"] + dyn["filesz"]:
        tag, val = struct.unpack_from("<II", data, off)
        off += 8
        if tag == 0:
            break
        if tag not in tags:
            tags[tag] = val
    if tags.get(1, 0) != 0 or tags.get(0x6ffffffb, 0) & 0x08000000:  # DT_NEEDED / FLAGS_1 NODEFLIB
        raise BuildError("DSO must not have DT_NEEDED libraries")
    secs = _sections(data)
    dynsym = next((s for s in secs if s["type"] == 11), None)   # SHT_DYNSYM
    if dynsym is None:
        raise BuildError("DSO has no .dynsym")
    strtab = secs[dynsym["link"]]
    st = strtab["offset"]
    undef = []
    for i in range(dynsym["size"] // 16):
        st_name, value, size, info, other, shndx = struct.unpack_from(
            "<IIIBBH", data, dynsym["offset"] + i * 16)
        if st_name == 0:
            continue
        if shndx == 0 and (info >> 4) != 0:
            end = data.find(b"\0", st + st_name)
            undef.append(data[st + st_name:end].decode("ascii", "replace"))
    if undef:
        raise BuildError(f"DSO has undefined dynamic symbols: {undef}")
    init_array = next((s for s in secs if s["name"] == ".init_array"), None)
    if init_array is None or init_array["size"] < 4:
        raise BuildError("DSO has no non-empty .init_array constructor table")
    relsec = next((s for s in secs if s["type"] in (4, 9) and s["name"] in
                   (".rel.dyn", ".rela.dyn")), None)
    init_reloc_count = 0
    if relsec is not None:
        step = 8 if relsec["type"] == 9 else 12
        for i in range(relsec["size"] // step):
            ro = struct.unpack_from("<I", data, relsec["offset"] + i * step)[0]
            if init_array["addr"] <= ro < init_array["addr"] + init_array["size"]:
                init_reloc_count += 1
    if init_reloc_count == 0:
        raise BuildError("DSO .init_array is not relocated (constructor pointer would be wrong)")
    if tags.get(25, 0) != init_array["addr"] or tags.get(27, 0) < 4:
        raise BuildError("DSO DT_INIT_ARRAY/DT_INIT_ARRAYSZ do not describe .init_array")
    return {"e_type": e_type, "e_machine": e_machine,
            "needed": tags.get(1, 0), "undefined_dynamic_symbols": undef,
            "init_array_size": init_array["size"],
            "init_array_relocations": init_reloc_count,
            "dt_init": tags.get(12, 0), "dt_init_array": tags.get(25, 0),
            "dt_init_arraysz": tags.get(27, 0)}


# --------------------------------------------------------------------------
# Build
# --------------------------------------------------------------------------
def build(out_dir: Path | None = None) -> dict:
    out_dir = Path(out_dir if out_dir is not None else BUILD).resolve()
    build_root = BUILD.resolve()
    if out_dir != build_root and build_root not in out_dir.parents:
        raise BuildError(f"refusing build outside {build_root}: {out_dir}")
    out_dir.mkdir(parents=True, exist_ok=True)
    zig = find_zig()
    if not zig:
        raise BuildError("no zig compiler found (set ZIG_EXE / PROBE_ZIG or PATH)")
    if not SRC.is_file():
        raise BuildError(f"missing source: {SRC}")
    ld_path = out_dir / LD_SCRIPT.name
    ld_path.write_text(LINKER_SCRIPT, encoding="ascii", newline="\n")
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(out_dir / "probe-zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(out_dir / "probe-zig-local")
    version = (_run([zig, "version"], env).stdout or "").strip()
    common = [zig, "cc", "-target", "arm-linux-gnueabi", "-mcpu=cortex_a9",
              "-mfloat-abi=soft", "-Os", "-std=gnu99", "-Wall", "-Wextra", "-Werror",
              "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
              "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
              "-ffunction-sections", "-fdata-sections", "-nostdlib"]
    elf_path = out_dir / ELF.name
    dso_path = out_dir / DSO.name
    cmd_elf = common + ["-fno-pic", "-fno-pie", "-static", "-no-pie",
                        f"-Wl,-T,{ld_path}", "-Wl,-z,max-page-size=4096",
                        "-Wl,--gc-sections", "-Wl,--build-id=none", "-s",
                        "-DA7R3_PROBE_ELF=1", "-o", str(elf_path), str(SRC)]
    cmd_dso = common + ["-fPIC", "-fvisibility=hidden", "-shared",
                        "-Wl,--no-gc-sections", "-Wl,--build-id=none",
                        "-Wl,-soname,a7r3_fsys_probe.so", "-s",
                        "-DA7R3_PROBE_DSO=1", "-DPR_DSO_FILE_OUTPUT=1",
                        "-o", str(dso_path), str(SRC)]
    for name, cmd in (("ELF", cmd_elf), ("DSO", cmd_dso)):
        p = _run(cmd, env)
        if p.returncode != 0:
            raise BuildError(f"{name} build failed (rc={p.returncode}):\n"
                             f"{(p.stderr or p.stdout)[-3000:]}")
    elf_data = elf_path.read_bytes()
    dso_data = dso_path.read_bytes()
    elf_info = check_probe_elf(elf_data)
    dso_info = check_probe_dso(dso_data)
    src_sha = hashlib.sha256(SRC.read_bytes()).hexdigest()
    report = {
        "format": "a7r3-fsys-probe-build-v1",
        "built_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "compiler": "zig cc", "compiler_version": version,
        "source": "persist/probe/a7r3_fsys_probe.c", "source_sha256": src_sha,
        "linker_script_sha256": hashlib.sha256(LINKER_SCRIPT.encode("ascii")).hexdigest(),
        "artifacts": {
            "elf": {"path": str(elf_path.relative_to(ROOT)).replace("\\", "/"),
                    "size": len(elf_data), "sha256": hashlib.sha256(elf_data).hexdigest(),
                    "md5": hashlib.md5(elf_data).hexdigest(), "elf": elf_info,
                    "command": cmd_elf},
            "dso": {"path": str(dso_path.relative_to(ROOT)).replace("\\", "/"),
                    "size": len(dso_data), "sha256": hashlib.sha256(dso_data).hexdigest(),
                    "md5": hashlib.md5(dso_data).hexdigest(), "elf": dso_info,
                    "command": cmd_dso},
        },
    }
    (out_dir / REPORT.name).write_text(json.dumps(report, indent=2) + "\n",
                                       encoding="utf-8", newline="\n")
    return report


def main() -> int:
    try:
        rep = build()
    except BuildError as exc:
        print(f"build failed: {exc}", file=sys.stderr)
        return 1
    for key in ("elf", "dso"):
        a = rep["artifacts"][key]
        print(f"{a['path']} size={a['size']} sha256={a['sha256']}")
    print(f"report: {REPORT.relative_to(ROOT).as_posix()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
