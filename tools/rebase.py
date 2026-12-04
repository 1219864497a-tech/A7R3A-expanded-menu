"""R3A symbol/relocation resolver used for the A7R3 -> A7R3A pure-RAM rebase.

Sub-commands
------------
  sym     <lib> <substr|exact>      list dynsym entries whose name contains substr
  got     <lib> <symbol>            GOT/PLT slot vaddr(s) for an imported symbol
  reloc   <lib> <vaddr>             relocation record at a virtual address
  slot    <lib> <vtable_sym> <idx>  vtable slot -> relocated target vaddr
  xref    <lib> <vaddr>             find abs32 pointers and BL callers of vaddr
  segs    <lib>                     PT_LOAD map

All addresses are "runtime offsets relative to the library base", i.e. the same
convention as the upstream A7R3 v3.10 offset table.
"""

from __future__ import annotations

import argparse
import struct
import sys

from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection


class Lib:
    def __init__(self, path: str):
        self.path = path
        self.fh = open(path, "rb")
        self.elf = ELFFile(self.fh)
        self.blob = open(path, "rb").read()
        self.segs = []
        for s in self.elf.iter_segments():
            if s["p_type"] == "PT_LOAD":
                self.segs.append((s["p_offset"], s["p_vaddr"], s["p_filesz"], s["p_memsz"]))
        self.syms = list(self.elf.get_section_by_name(".dynsym").iter_symbols())
        self.by_name = {}
        for i, s in enumerate(self.syms):
            self.by_name.setdefault(s.name, []).append((i, s))
        # relocation index: vaddr -> (type, symname, addend)
        self.rel_by_addr = {}
        self.rel_by_sym = {}
        for sec in self.elf.iter_sections():
            if not isinstance(sec, RelocationSection):
                continue
            for r in sec.iter_relocations():
                off = r["r_offset"]
                symname = ""
                info = r["r_info_sym"]
                if info:
                    symname = self.syms[info].name
                addend = None
                if sec["sh_type"] == "SHT_RELA":
                    addend = r["r_addend"]
                else:
                    word = self.read_vaddr(off, 4)
                    if word is not None:
                        addend = struct.unpack("<I", word)[0]
                rec = (r["r_info_type"], symname, addend, sec.name, off)
                self.rel_by_addr[off] = rec
                self.rel_by_sym.setdefault(symname, []).append(rec)

    # ---------------------------------------------------------------- helpers
    def read_vaddr(self, vaddr: int, size: int):
        for poff, pvaddr, filesz, _mem in self.segs:
            if pvaddr <= vaddr < pvaddr + filesz:
                start = poff + (vaddr - pvaddr)
                return self.blob[start:start + size]
        return None

    def word(self, vaddr: int) -> int:
        b = self.read_vaddr(vaddr, 4)
        return struct.unpack("<I", b)[0] if b else 0

    def seg_of(self, vaddr: int):
        for poff, pvaddr, filesz, memsz in self.segs:
            if pvaddr <= vaddr < pvaddr + memsz:
                return (poff, pvaddr, filesz, memsz)
        return None


def cmd_segs(lib: Lib, _a):
    print(lib.path)
    for poff, pvaddr, filesz, memsz in lib.segs:
        print(f"  off=0x{poff:08x} vaddr=0x{pvaddr:08x} filesz=0x{filesz:08x} memsz=0x{memsz:08x}")


def cmd_sym(lib: Lib, a):
    needle = a.query
    rows = []
    for s in lib.syms:
        if not s.name:
            continue
        if (needle == s.name) if a.exact else (needle in s.name):
            rows.append(s)
    for s in rows[: a.limit]:
        bind = s["st_info"]["bind"]
        typ = s["st_info"]["type"]
        print(f"0x{s['st_value']:08x} sz={s['st_size']:<6} {bind:<7} {typ:<10} {s.name}")
    print(f"-- {len(rows)} hit(s)")


def cmd_got(lib: Lib, a):
    recs = lib.rel_by_sym.get(a.symbol, [])
    if not recs:
        print("no relocation for symbol", a.symbol)
    for typ, name, addend, sec, off in recs:
        print(f"slot=0x{off:08x} type={typ} sec={sec} addend=0x{(addend or 0):08x} sym={name}")


def cmd_reloc(lib: Lib, a):
    rec = lib.rel_by_addr.get(a.vaddr)
    if not rec:
        print(f"no relocation at 0x{a.vaddr:08x}")
        return
    typ, name, addend, sec, off = rec
    print(f"vaddr=0x{off:08x} type={typ} sym={name} addend=0x{(addend or 0):08x} sec={sec}")


def cmd_slot(lib: Lib, a):
    hits = lib.by_name.get(a.vtable)
    if not hits:
        print("no such symbol", a.vtable)
        return
    _idx, sym = hits[0]
    base = sym["st_value"]
    addr = base + 4 * a.index
    word = lib.word(addr)
    rec = lib.rel_by_addr.get(addr)
    print(f"{a.vtable} base=0x{base:08x} size={sym['st_size']}")
    print(f"  slot[{a.index}] @0x{addr:08x} word=0x{word:08x} reloc={rec}")
    if rec and rec[1] == "":
        print(f"  -> relative target = 0x{word:08x}")


def cmd_xref(lib: Lib, a):
    target = a.vaddr
    pat = struct.pack("<I", target)
    hits = []
    idx = 0
    while True:
        idx = lib.blob.find(pat, idx)
        if idx < 0:
            break
        hits.append(idx)
        idx += 1
    print(f"abs32 references: {len(hits)}")
    for h in hits[:40]:
        v = None
        for poff, pvaddr, filesz, _m in lib.segs:
            if poff <= h < poff + filesz:
                v = pvaddr + (h - poff)
                break
        print(f"  file=0x{h:08x} vaddr={('0x%08x' % v) if v is not None else '?'}")


def _find_abs32(lib: Lib, target: int, lo: int = 0, hi: int = 1 << 32):
    pat = struct.pack("<I", target)
    out, idx = [], 0
    segs = [(poff, pvaddr, filesz) for poff, pvaddr, filesz, _m in lib.segs]
    while True:
        idx = lib.blob.find(pat, idx)
        if idx < 0:
            break
        for poff, pvaddr, filesz in segs:
            if poff <= idx < poff + filesz:
                v = pvaddr + (idx - poff)
                if lo <= v < hi:
                    out.append(v)
                break
        idx += 1
    return out


def cmd_str(lib: Lib, a):
    needle = a.query.encode()
    idx, hits = 0, []
    while True:
        idx = lib.blob.find(needle, idx)
        if idx < 0:
            break
        for poff, pvaddr, filesz, _m in lib.segs:
            if poff <= idx < poff + filesz:
                hits.append((idx, pvaddr + (idx - poff)))
                break
        idx += 1
    for f, v in hits[:20]:
        print(f"file=0x{f:08x} vaddr=0x{v:08x}")
    print(f"-- {len(hits)} hit(s)")


def cmd_vt(lib: Lib, a):
    """Resolve a vtable base through its RTTI name string."""
    name = a.query
    cands = []
    for enc in (name, name.lstrip("0123456789")):
        idx, needle = 0, enc.encode()
        while True:
            idx = lib.blob.find(needle, idx)
            if idx < 0:
                break
            for poff, pvaddr, filesz, _m in lib.segs:
                if poff <= idx < poff + filesz:
                    cands.append((pvaddr + (idx - poff), enc))
                    break
            idx += 1
    if not cands:
        print("typeinfo name string not found:", name)
        return
    for sv, enc in cands[:6]:
        # typeinfo object: name pointer sits at typeinfo+4
        for ti_name_field in _find_abs32(lib, sv):
            ti = ti_name_field - 4
            # vtable header: [offset_to_top][typeinfo ptr]; _ZTV points at offset_to_top
            for tv_ref in _find_abs32(lib, ti):
                base = tv_ref - 4
                w0, w1 = lib.word(base), lib.word(base + 4)
                print(f"string={enc!r} @0x{sv:08x} typeinfo=0x{ti:08x} vtable=0x{base:08x} "
                      f"(w0=0x{w0:08x} w1=0x{w1:08x})")
        print("--")


def cmd_vdump(lib: Lib, a):
    base = int(a.query, 0)
    n = a.index or 8
    print(f"vtable base=0x{base:08x}")
    for i in range(-2, n):
        addr = base + 4 * i
        w = lib.word(addr)
        rec = lib.rel_by_addr.get(addr)
        nm = ""
        for s in lib.syms:
            if s["st_value"] and s["st_value"] & ~1 == w & ~1 and s["st_info"]["type"] == "STT_FUNC":
                nm = s.name
                break
        print(f"  [{i:>3}] +0x{4*i:<5x} 0x{addr:08x} = 0x{w:08x} {nm[:70]}")


def cmd_slotof(lib: Lib, a):
    """Find every relocation slot whose value points at `target`."""
    target = int(a.query, 0)
    for sec in lib.elf.iter_sections():
        if not isinstance(sec, RelocationSection):
            continue
        for r in sec.iter_relocations():
            off = r["r_offset"]
            sym_i = r["r_info_sym"]
            addend = r["r_addend"] if sec["sh_type"] == "SHT_RELA" else None
            if addend is None:
                b = lib.read_vaddr(off, 4)
                addend = struct.unpack("<I", b)[0] if b else 0
            if (addend & ~1) == (target & ~1):
                sn = lib.syms[sym_i].name if sym_i else "(relative)"
                print(f"  slot=0x{off:08x} type={r['r_info_type']:<3} sec={sec.name:<10} addend=0x{addend:08x} sym={sn}")


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["segs", "sym", "got", "reloc", "slot", "xref", "str", "vt", "vdump", "slotof"])
    ap.add_argument("lib")
    ap.add_argument("query", nargs="?", default="")
    ap.add_argument("index", nargs="?", type=int, default=0)
    ap.add_argument("--exact", action="store_true")
    ap.add_argument("--limit", type=int, default=80)
    ap.add_argument("--vaddr", type=lambda s: int(s, 0), default=0)
    a = ap.parse_args(argv[1:])
    lib = Lib(a.lib)
    if a.cmd == "sym":
        cmd_sym(lib, a)
    elif a.cmd == "got":
        a.symbol = a.query
        cmd_got(lib, a)
    elif a.cmd == "reloc":
        a.vaddr = int(a.query, 0) if a.query else a.vaddr
        cmd_reloc(lib, a)
    elif a.cmd == "slot":
        a.vtable = a.query
        cmd_slot(lib, a)
    elif a.cmd == "xref":
        a.vaddr = int(a.query, 0) if a.query else a.vaddr
        cmd_xref(lib, a)
    elif a.cmd == "str":
        cmd_str(lib, a)
    elif a.cmd == "vt":
        cmd_vt(lib, a)
    elif a.cmd == "vdump":
        cmd_vdump(lib, a)
    elif a.cmd == "slotof":
        cmd_slotof(lib, a)
    else:
        cmd_segs(lib, a)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
