"""Offline helper for the A7R3A SD persistence layout prototype.

This module only reads/writes files below a directory you name (the fake SD's
``A7R3EXT\\PERSIST`` directory).  It never opens a camera, a block device or
any flash path.  The byte formats here are the independent Python description
of persist/persist_format.h; tests check that the C implementation accepts
exactly these records.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import struct
import sys
from pathlib import Path

MANIFEST_SIZE = 160
STATE_SIZE = 96
FORMAT_VERSION = 1
LOADER_ABI = 1
FL4_ABI_REQUIRED = 3
PLUGIN_MIN = 4096
PLUGIN_MAX = 3 * 1024 * 1024
FL4_MIN = 1024
FL4_MAX = 256 * 1024

MANIFEST_MAGIC = b"A7R3EXT\x00"
STATE_MAGIC = b"A7R3ST01"
STATE_OK = 1
STATE_TRYING = 2
STATE_NAMES = {STATE_OK: "OK", STATE_TRYING: "TRYING"}
STATE_CODES = {v: k for k, v in STATE_NAMES.items()}
SLOT_IDS = {"A": 0, "B": 1}
SLOT_NAMES = {v: k for k, v in SLOT_IDS.items()}

DISABLE_NAME = "DISABLE"
STATE_NAME = "STATE.BIN"
MANIFEST_NAMES = {0: "SLOT_A.MF", 1: "SLOT_B.MF"}
PLUGIN_NAMES = {0: "PLUGIN_A.SO", 1: "PLUGIN_B.SO"}
FL4_NAMES = {0: "FL4_A.KO", 1: "FL4_B.KO"}


def _slot_id(slot) -> int:
    if isinstance(slot, int) and slot in SLOT_NAMES:
        return slot
    key = str(slot).upper().replace("SLOT_", "").replace("SLOT", "")
    if key in ("0", "1"):
        return int(key)
    if key not in SLOT_IDS:
        raise ValueError("slot must be A or B (or 0/1)")
    return SLOT_IDS[key]


def build_manifest(slot, seq: int, plugin: bytes, fl4: bytes, *,
                   loader_abi: int = LOADER_ABI,
                   fl4_abi: int = FL4_ABI_REQUIRED,
                   format_version: int = FORMAT_VERSION,
                   flags: int = 0,
                   plugin_size: int | None = None,
                   fl4_size: int | None = None,
                   plugin_sha256: bytes | None = None,
                   fl4_sha256: bytes | None = None,
                   flags2: int = 0) -> bytes:
    """Build a fixed 160-byte manifest.  Keyword overrides exist so tests can
    build deliberately invalid records (wrong ABI/flags/self-digest)."""
    slot_id = _slot_id(slot)
    ps = len(plugin) if plugin_size is None else int(plugin_size)
    fs = len(fl4) if fl4_size is None else int(fl4_size)
    psha = hashlib.sha256(plugin).digest() if plugin_sha256 is None else bytes(plugin_sha256)
    fsha = hashlib.sha256(fl4).digest() if fl4_sha256 is None else bytes(fl4_sha256)
    if len(psha) != 32 or len(fsha) != 32:
        raise ValueError("sha256 fields must be 32 bytes")
    head = struct.pack("<8sHHBBBBIIII", MANIFEST_MAGIC, format_version,
                       MANIFEST_SIZE, slot_id, loader_abi, fl4_abi, flags,
                       seq, ps, fs, flags2)
    assert len(head) == 32
    body = head + psha + fsha + b"\x00" * 32
    assert len(body) == 128
    return body + hashlib.sha256(body).digest()


def decode_manifest(data: bytes) -> dict:
    """Strict decode of a 160-byte manifest; raises ValueError if malformed."""
    if len(data) != MANIFEST_SIZE:
        raise ValueError("manifest length is not 160")
    magic, fmt, size, slot_id, loader_abi, fl4_abi, flags, seq, psize, fsize, flags2 = \
        struct.unpack_from("<8sHHBBBBIIII", data, 0)
    if magic != MANIFEST_MAGIC or fmt != FORMAT_VERSION or size != MANIFEST_SIZE:
        raise ValueError("manifest envelope mismatch")
    if slot_id not in SLOT_NAMES or loader_abi != LOADER_ABI or fl4_abi != FL4_ABI_REQUIRED:
        raise ValueError("manifest slot/ABI mismatch")
    if flags or flags2:
        raise ValueError("manifest flags must be zero")
    if not (1 <= seq <= 0xFFFFFFFF):
        raise ValueError("manifest sequence must be nonzero")
    if not (PLUGIN_MIN <= psize <= PLUGIN_MAX) or not (FL4_MIN <= fsize <= FL4_MAX):
        raise ValueError("manifest payload size out of prototype limits")
    if data[96:128] != b"\x00" * 32:
        raise ValueError("manifest reserved bytes must be zero")
    if hashlib.sha256(data[:128]).digest() != data[128:160]:
        raise ValueError("manifest self sha256 mismatch")
    return {
        "slot_id": slot_id, "slot": SLOT_NAMES[slot_id], "seq": seq,
        "plugin_size": psize, "fl4_size": fsize,
        "plugin_sha256": data[32:64], "fl4_sha256": data[64:96],
        "digest": data[128:160], "loader_abi": loader_abi,
        "fl4_abi": fl4_abi,
    }


def build_state(state, slot, seq: int, manifest_digest: bytes, *,
                loader_abi: int = LOADER_ABI,
                format_version: int = FORMAT_VERSION,
                reserved_byte: int = 0) -> bytes:
    code = STATE_CODES[state.upper()] if isinstance(state, str) else int(state)
    slot_id = _slot_id(slot)
    if len(manifest_digest) != 32:
        raise ValueError("manifest digest must be 32 bytes")
    body = struct.pack("<8sHHBBBBII", STATE_MAGIC, format_version, STATE_SIZE,
                       code, slot_id, loader_abi, reserved_byte, seq, 0)
    body += b"\x00" * 8 + bytes(manifest_digest)
    assert len(body) == 64
    return body + hashlib.sha256(body).digest()


class LayoutError(RuntimeError):
    """Offline layout tool refuses an unsafe overwrite/recovery."""


FL4_VERMAGIC = b"vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 "


def _elf32_shape_ok(data: bytes, want_type: int, need_phdr: bool) -> bool:
    """Mirror the C structural check (not an ABI validation)."""
    if len(data) < 52 or data[:7] != b"\x7fELF\x01\x01\x01":
        return False
    e_type, e_machine, e_version = struct.unpack_from("<HHI", data, 16)
    if (e_type, e_machine, e_version) != (want_type, 40, 1):
        return False
    if struct.unpack_from("<H", data, 40)[0] != 52:
        return False
    phoff = struct.unpack_from("<I", data, 28)[0]
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    if phnum == 0:
        return not need_phdr
    if phnum > 64 or phentsize != 32 or phoff < 52 or phoff > len(data):
        return False
    if phnum * phentsize > len(data) - phoff:
        return False
    return True


def _plugin_bytes_ok(plugin: bytes) -> bool:
    return (PLUGIN_MIN <= len(plugin) <= PLUGIN_MAX
            and _elf32_shape_ok(plugin, 3, True))


def _fl4_bytes_ok(fl4: bytes) -> bool:
    return (FL4_MIN <= len(fl4) <= FL4_MAX
            and _elf32_shape_ok(fl4, 1, False)
            and FL4_VERMAGIC in fl4)


def _slot_state(sd: Path, sid: int):
    """Return (manifest, valid_payload) for one slot, or (None, False)."""
    try:
        m = decode_manifest((Path(sd) / MANIFEST_NAMES[sid]).read_bytes())
    except (OSError, ValueError):
        return None, False
    try:
        plugin = (Path(sd) / PLUGIN_NAMES[sid]).read_bytes()
        fl4 = (Path(sd) / FL4_NAMES[sid]).read_bytes()
    except OSError:
        return m, False
    ok = (len(plugin) == m["plugin_size"] and len(fl4) == m["fl4_size"]
          and hashlib.sha256(plugin).digest() == m["plugin_sha256"]
          and hashlib.sha256(fl4).digest() == m["fl4_sha256"]
          and _plugin_bytes_ok(plugin) and _fl4_bytes_ok(fl4))
    return m, ok


def valid_slots(sd: Path) -> dict:
    """Offline mirror of the loader's fully-valid slot set (manifest+payload)."""
    out = {}
    for sid in (0, 1):
        m, ok = _slot_state(sd, sid)
        if m is not None and ok:
            out[sid] = m
    return out


def pick_clean_slot(sd: Path):
    """Which slot would the loader choose on a clean boot?  Highest seq wins,
    A (id 0) breaks ties.  None if no slot fully validates."""
    valid = valid_slots(sd)
    if not valid:
        return None
    return max(valid, key=lambda sid: (valid[sid]["seq"], -sid))


def decode_state(data: bytes) -> dict:
    if len(data) != STATE_SIZE:
        raise ValueError("state length is not 96")
    magic, fmt, size, code, slot_id, loader_abi, reserved, seq, reserved2 = \
        struct.unpack_from("<8sHHBBBBII", data, 0)
    if magic != STATE_MAGIC or fmt != FORMAT_VERSION or size != STATE_SIZE:
        raise ValueError("state envelope mismatch")
    if code not in STATE_NAMES or slot_id not in SLOT_NAMES or loader_abi != LOADER_ABI:
        raise ValueError("state field mismatch")
    if reserved != 0 or reserved2 != 0 or data[20:32] != b"\x00" * 12:
        raise ValueError("state reserved bytes must be zero")
    if seq == 0:
        raise ValueError("state sequence must be nonzero")
    if hashlib.sha256(data[:64]).digest() != data[64:96]:
        raise ValueError("state self sha256 mismatch")
    return {"state": STATE_NAMES[code], "state_code": code,
            "slot_id": slot_id, "slot": SLOT_NAMES[slot_id], "seq": seq,
            "manifest_digest": data[32:64]}


def _fsync_dir(path: Path) -> None:
    if os.name == "nt":
        return
    try:
        fd = os.open(str(path), os.O_RDONLY)
    except OSError:
        return
    try:
        os.fsync(fd)
    except OSError:
        pass
    finally:
        os.close(fd)


def _write_bytes(path: Path, data: bytes) -> None:
    with open(path, "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())


def _max_existing_seq(sd: Path) -> int:
    mx = 0
    for m in valid_slots(sd).values():
        mx = max(mx, m["seq"])
    try:
        st = read_state(sd)
    except (OSError, ValueError):
        st = None
    if st is not None:
        mx = max(mx, st["seq"])
    return mx


def write_slot(sd: Path, slot, seq: int, plugin: bytes, fl4: bytes, *,
               manifest: bytes | None = None, force: bool = False,
               **kwargs) -> bytes:
    """Write payload files first, then the manifest last (the commit marker).

    Safety: (a) refuses to overwrite a slot that already has any file unless
    force=True (so a good slot / a TRYING slot's payload is never clobbered
    by a plain update), and (b) the new seq must be strictly greater than
    every existing valid manifest seq and any parseable STATE seq, even with
    force.  Returns the manifest bytes (and hence the slot's digest)."""
    sd = Path(sd)
    sid = _slot_id(slot)
    occupied = [n for n in (PLUGIN_NAMES[sid], FL4_NAMES[sid], MANIFEST_NAMES[sid])
                if (sd / n).exists()]
    if occupied and not force:
        raise LayoutError(
            "slot %s already has files (%s); refusing to overwrite without "
            "force=True (write the other slot, or pass --force deliberately)"
            % (SLOT_NAMES[sid], ", ".join(occupied)))
    mx = _max_existing_seq(sd)
    if int(seq) <= mx:
        raise LayoutError(
            "seq %d is not strictly greater than existing max seq %d; "
            "refusing non-increasing sequence" % (seq, mx))
    sd.mkdir(parents=True, exist_ok=True)
    mf = build_manifest(sid, seq, plugin, fl4, **kwargs) if manifest is None else bytes(manifest)
    _write_bytes(sd / PLUGIN_NAMES[sid], plugin)
    _write_bytes(sd / FL4_NAMES[sid], fl4)
    _write_bytes(sd / MANIFEST_NAMES[sid], mf)
    _fsync_dir(sd)
    return mf


def read_manifest(sd: Path, slot) -> dict | None:
    sid = _slot_id(slot)
    path = Path(sd) / MANIFEST_NAMES[sid]
    if not path.exists():
        return None
    return decode_manifest(path.read_bytes())


def write_state(sd: Path, state, slot, seq: int, manifest_digest: bytes) -> bytes:
    data = build_state(state, slot, seq, manifest_digest)
    _write_bytes(Path(sd) / STATE_NAME, data)
    return data


def read_state(sd: Path) -> dict | None:
    path = Path(sd) / STATE_NAME
    if not path.exists():
        return None
    return decode_state(path.read_bytes())


def write_disable(sd: Path, content: bytes = b"") -> None:
    sd = Path(sd)
    sd.mkdir(parents=True, exist_ok=True)
    _write_bytes(sd / DISABLE_NAME, content)


def clear_disable(sd: Path) -> None:
    try:
        (Path(sd) / DISABLE_NAME).unlink()
    except FileNotFoundError:
        pass


def remove_state(sd: Path) -> None:
    """Raw user action: delete STATE.BIN with NO safety check.  Prefer
    recover_state()/`recover`, which refuses unsafe deletions.  The loader
    itself never deletes state."""
    try:
        (Path(sd) / STATE_NAME).unlink()
    except FileNotFoundError:
        pass


def recover_state(sd: Path, *, force: bool = False) -> str:
    """USER recovery helper.  Deletes STATE.BIN only when doing so cannot
    discard an OK good record or re-arm the exact TRYING version.

    - STATE OK: refused unless force=True (would lose the good-slot record).
    - STATE invalid: refused unless force=True (cannot tell what was good).
    - STATE TRYING: refused unless force=True when the same slot/seq/digest
      still validates as the clean-boot winner (deleting state would retry
      it).  Fix/remove that slot first, then rerun.
    """
    sd = Path(sd)
    path = sd / STATE_NAME
    if not path.exists():
        return "no STATE.BIN; nothing to do"
    try:
        st = read_state(sd)
    except (OSError, ValueError) as e:
        if not force:
            raise LayoutError(
                "STATE.BIN is invalid (%s); deleting it would discard the only "
                "breadcrumb. Inspect/fix the slots, then use --force explicitly."
                % e)
        path.unlink()
        return "deleted invalid STATE.BIN (forced; inspect slots manually)"
    if st["state"] == "OK":
        if not force:
            raise LayoutError(
                "STATE.BIN is OK (slot %s seq %d): deleting it would lose the "
                "good-slot record. Use --force only if you intend to reset "
                "the selection." % (st["slot"], st["seq"]))
        path.unlink()
        return "deleted OK STATE.BIN for slot %s seq %d (forced)" % (
            st["slot"], st["seq"])
    # TRYING
    sid = st["slot_id"]
    pick = pick_clean_slot(sd)
    m, ok = _slot_state(sd, sid)
    same_attempt = (m is not None and ok
                    and m["seq"] == st["seq"]
                    and m["digest"] == st["manifest_digest"])
    if not force and pick == sid and same_attempt:
        raise LayoutError(
            "STATE.BIN is TRYING slot %s seq %d and that exact version still "
            "validates as the clean-boot winner; deleting STATE would retry "
            "it. Remove/fix the bad slot (or install a strictly higher seq "
            "fix) first, then rerun recover." % (st["slot"], st["seq"]))
    path.unlink()
    nxt = pick_clean_slot(sd)
    return "deleted TRYING STATE.BIN; clean-boot winner now: %s" % (
        ("slot " + SLOT_NAMES[nxt]) if nxt is not None else "(none)")


def _cmd_install(args) -> int:
    sd = Path(args.sd)
    sid = _slot_id(args.slot)
    plugin = Path(args.plugin).read_bytes()
    fl4 = Path(args.fl4).read_bytes()
    if not (PLUGIN_MIN <= len(plugin) <= PLUGIN_MAX):
        print("plugin size outside prototype limits", file=sys.stderr)
        return 2
    if not (FL4_MIN <= len(fl4) <= FL4_MAX):
        print("FL4 size outside prototype limits", file=sys.stderr)
        return 2
    plugin_head = plugin[:52]
    fl4_head = fl4[:52]
    if not (len(plugin_head) == 52 and plugin_head[:4] == b"\x7fELF" and plugin_head[4] == 1
            and plugin_head[5] == 1 and plugin_head[16] == 3 and plugin_head[18] == 40):
        print("plugin is not ELF32 LSB ET_DYN EM_ARM", file=sys.stderr)
        return 2
    if not (len(fl4_head) == 52 and fl4_head[:4] == b"\x7fELF" and fl4_head[4] == 1
            and fl4_head[5] == 1 and fl4_head[16] == 1 and fl4_head[18] == 40
            and b"vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 " in fl4):
        print("FL4 is not the expected ELF32 ET_REL ARM A7R3A ABI-3 build", file=sys.stderr)
        return 2
    try:
        st = read_state(sd)
    except ValueError as e:
        # A damaged STATE does not hide whether a slot's files exist: do not
        # guess and do not clear it here.  write_slot() still protects every
        # occupied slot unless --force is given.  The user must repair STATE
        # with the explicit recover tool afterwards.
        print("WARNING: existing STATE.BIN is invalid (%s); it is left untouched"
              % e, file=sys.stderr)
        st = None
    if st is not None and st["state"] == "TRYING":
        print("NOTE: STATE.BIN is TRYING (slot %s seq %d); any existing slot "
              "files are protected from overwrite without --force"
              % (st["slot"], st["seq"]), file=sys.stderr)
    try:
        mf = write_slot(sd, sid, args.seq, plugin, fl4, force=args.force)
    except LayoutError as e:
        print(str(e), file=sys.stderr)
        return 2
    m = decode_manifest(mf)
    print("wrote slot %s seq=%d manifest_digest=%s" % (m["slot"], m["seq"], m["digest"].hex()))
    return 0


def _cmd_show(args) -> int:
    sd = Path(args.sd)
    for sid in (0, 1):
        path = sd / MANIFEST_NAMES[sid]
        if not path.exists():
            print("slot %s: (no manifest)" % SLOT_NAMES[sid])
            continue
        try:
            m = decode_manifest(path.read_bytes())
            print("slot %s: seq=%d digest=%s plugin=%d fl4=%d" % (
                m["slot"], m["seq"], m["digest"].hex()[:16], m["plugin_size"], m["fl4_size"]))
        except ValueError as e:
            print("slot %s: INVALID (%s)" % (SLOT_NAMES[sid], e))
    if (sd / DISABLE_NAME).exists():
        print("DISABLE marker: present (loader no-op)")
    try:
        st = read_state(sd)
        print("state: " + ("(none => clean)" if st is None else
                           "%s slot=%s seq=%d" % (st["state"], st["slot"], st["seq"])))
    except ValueError as e:
        print("state: INVALID (%s)" % e)
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    ins = sub.add_parser("install", help="stage one slot (payloads first, manifest last)")
    ins.add_argument("--sd", required=True, type=Path)
    ins.add_argument("--slot", required=True, choices=["A", "B", "0", "1"])
    ins.add_argument("--seq", required=True, type=int)
    ins.add_argument("--plugin", required=True, type=Path)
    ins.add_argument("--fl4", required=True, type=Path)
    ins.add_argument("--force", action="store_true")
    ins.set_defaults(func=_cmd_install)
    dis = sub.add_parser("disable", help="create the DISABLE marker")
    dis.add_argument("--sd", required=True, type=Path)
    dis.set_defaults(func=lambda a: (write_disable(a.sd), 0)[1])
    ena = sub.add_parser("enable", help="remove the DISABLE marker")
    ena.add_argument("--sd", required=True, type=Path)
    ena.set_defaults(func=lambda a: (clear_disable(a.sd), 0)[1])
    rec = sub.add_parser("recover", help="USER recovery: delete STATE.BIN only when safe")
    rec.add_argument("--sd", required=True, type=Path)
    rec.add_argument("--force", action="store_true")
    rec.set_defaults(func=_cmd_recover)
    sho = sub.add_parser("show", help="print slots/state (read-only)")
    sho.add_argument("--sd", required=True, type=Path)
    sho.set_defaults(func=_cmd_show)
    args = ap.parse_args(argv)
    return int(args.func(args) or 0)


def _cmd_recover(args) -> int:
    try:
        msg = recover_state(args.sd, force=args.force)
    except LayoutError as e:
        print(str(e), file=sys.stderr)
        return 2
    print(msg)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
