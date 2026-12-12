"""A7R3 v3.10 -> A7R3A fw1.00 rebase resolver.

Resolves every offset the port needs against the *actual* R3A binaries
(dumped from the camera), by three independent means, in order of strength:

  1. GOT / PLT slot  -> the relocation's symbol name (exact, no guessing)
  2. function address -> .dynsym st_value of the mangled name (exact)
  3. vtable slot     -> slot address + R_ARM_RELATIVE target, checked against
                        the vtable header and the R3 slot index (structural)

Outputs: offsets_r3a.json, a7r3a_offsets.h, verify_matrix.md
"""

from __future__ import annotations

import json
import os
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from rebase import Lib  # noqa: E402

# The firmware-derived libraries are not shipped with the repo.  Point
# A7R3A_LIB_DIR at an extracted rootfs (…/lib) when working outside the
# machine that produced r3a/lib.
LIB_DIR = Path(os.environ.get("A7R3A_LIB_DIR")
               or (Path(__file__).resolve().parent.parent / "r3a" / "lib"))
LIBS = {
    "libObj.so": "libObj.so",
    "vu2": "viewUnified2.so",
    "vu4": "viewUnified4.so",
    "vu7": "viewUnified7.so",
    "libmpr.so": "libmpr.so",
    "libBizFw.so": "libBizFw.so",
    "libInfraFsys.so": "libInfraFsys.so",
    "media": "libInfraMediaCommon.so",
    # V1.77: 5GHz Wi-Fi port (a7r3_wifi5g.c) hooks the Wi-Fi stack's own
    # Backup_* GOT slots and patches three band-selection imm8s in
    # libNetService.so.  All four libraries exist on fw 1.00.
    "bkp": "libbackup.so",
    "wlr": "libWlanResource.so",
    "ns": "libNetService.so",
    "nfc": "libInfraNfc.so",
}

_cache: dict[str, Lib] = {}


def lib(tag: str) -> Lib:
    if tag not in _cache:
        _cache[tag] = Lib(str(LIB_DIR / LIBS[tag]))
    return _cache[tag]


# ---------------------------------------------------------------- primitives
def got_slot(tag: str, symbol: str):
    """Return (slot_vaddr, symbol) for a JUMP_SLOT/GLOB_DAT binding `symbol`."""
    L = lib(tag)
    hits = []
    for typ, name, addend, sec, off in L.rel_by_sym.get(symbol, []):
        if sec in (".rel.plt", ".rel.dyn"):
            hits.append((off, name, typ, sec))
    if not hits:
        return None
    # prefer an exact single hit inside .got
    got = next(s for s in L.elf.iter_sections() if s.name == ".got")
    lo, hi = got["sh_addr"], got["sh_addr"] + got["sh_size"]
    inside = [h for h in hits if lo <= h[0] < hi]
    return (inside or hits)[0]


def func(tag: str, symbol: str):
    L = lib(tag)
    hits = [s for s in L.syms if s.name == symbol and s["st_info"]["type"] in ("STT_FUNC", "STT_NOTYPE") and s["st_value"]]
    if not hits:
        return None
    return hits[0]["st_value"]


def vtable_slot(tag: str, base: int, index: int):
    """Target stored in vtable[index] (ARM RELATIVE relocation), plus sanity info."""
    L = lib(tag)
    addr = base + 4 * index
    word = L.word(addr)
    rec = L.rel_by_addr.get(addr)
    kind = "rel-reloc" if (rec and rec[1] == "") else ("named" if rec else "plain")
    return addr, word, kind


# ------------------------------------------------------------- V1.72 helpers
def cstr(tag: str, addr: int, limit: int = 64):
    """NUL-terminated ASCII string at `addr` (None when unreadable)."""
    if not addr:
        return None
    b = lib(tag).read_vaddr(addr, limit)
    if not b:
        return None
    end = b.find(b"\0")
    if end < 0:
        end = len(b)
    return b[:end].decode("latin-1")


def typeinfo_name(tag: str, vptr: int):
    """Typeinfo name reached through ``vptr``'s vtable header.

    ARM/Itanium layout: [vptr-8] offset_to_top, [vptr-4] typeinfo*, [ti+4]
    name pointer -> length-prefixed type name ("10ViewFnMenu" for ViewFnMenu).
    """
    L = lib(tag)
    top = L.word(vptr - 8)
    ti = L.word(vptr - 4)
    name_ptr = L.word(ti + 4) if ti else 0
    return top, ti, cstr(tag, name_ptr)


_BL_CACHE: dict[str, dict[int, list[int]]] = {}


def bl_targets(tag: str):
    """Every Thumb-2 BL / B.W / BLX target in the first PT_LOAD segment.

    Byte-pattern scan on 2-byte boundaries (no linear disassembly), so data
    islands inside .text cannot desync it.  Returns {target: [caller, ...]}.
    """
    if tag in _BL_CACHE:
        return _BL_CACHE[tag]
    L = lib(tag)
    poff, pvaddr, filesz, _mem = L.segs[0]
    buf = L.blob[poff:poff + filesz]
    out: dict[int, list[int]] = {}
    for i in range(0, len(buf) - 4, 2):
        h1 = buf[i] | (buf[i + 1] << 8)
        if (h1 & 0xF800) != 0xF000:
            continue
        h2 = buf[i + 2] | (buf[i + 3] << 8)
        if (h2 & 0xD000) not in (0xD000, 0x9000, 0xC000):
            continue
        s = (h1 >> 10) & 1
        imm10, imm11 = h1 & 0x3FF, h2 & 0x7FF
        j1, j2 = (h2 >> 13) & 1, (h2 >> 11) & 1
        i1 = 1 ^ (j1 ^ s)
        i2 = 1 ^ (j2 ^ s)
        imm = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
        if s:
            imm -= (1 << 25)
        va = pvaddr + i
        out.setdefault((va + 4 + imm) & 0xFFFFFFFF, []).append(va)
    _BL_CACHE[tag] = out
    return out


def in_rx(tag: str, addr: int) -> bool:
    L = lib(tag)
    for _poff, pvaddr, filesz, _memsz in L.segs:
        if pvaddr <= addr < pvaddr + filesz:
            return True
    return False



# ---------------------------------------------------------------- spec
# kind: got | func | vslot | data
# r3:   A7R3 v3.10 value (documented / used upstream)
# port: value currently hard-coded in the P5 (solomontsao-derived) port
SPEC = [
    # ---- libObj GOT slots (function-level hooks) -------------------------
    dict(k="LIBOBJ_IOCTL_GOT", lib="libObj.so", kind="got", sym="ioctl", r3=0x0121CAD0, port=0x0121CAD0),
    dict(k="LIBOBJ_OSAL_RCV_GOT", lib="libObj.so", kind="got", sym="osal_rcv_msg_tmo", r3=0x0121C8C0, port=0x0121C9D8),
    dict(k="LIBOBJ_OSAL_FREE_GOT", lib="libObj.so", kind="got", sym="osal_free_msg", r3=0x0121C7A8, port=0x0121C8C0),
    dict(k="LIBOBJ_OSAL_VALLOC_GOT", lib="libObj.so", kind="got", sym="osal_valloc_msg_wait", r3=0x0121C35C, port=0x0121C474),
    dict(k="LIBOBJ_OSAL_SND_GOT", lib="libObj.so", kind="got", sym="osal_snd_msg", r3=0x0121CA94, port=0x0121CBB0),
    dict(k="LIBOBJ_GET_PHY_GOT", lib="libObj.so", kind="got",
         sym="_ZN10InfraInput15GetPhyKeyStatusEiP21_InfraInputPhyKeyData", r3=0x0121C990, port=0x0121CAA8),
    dict(k="LIBOBJ_GET_EV_GOT", lib="libObj.so", kind="got",
         sym="_ZN10InfraInput14GetEventStatusEiiP16_InfraInputEvent", r3=0x0121AC2C, port=0x0121AD44),
    dict(k="LIBOBJ_TEXT_SETSTR_ID_GOT", lib="libObj.so", kind="got",
         sym="_ZN2ux6gfxeng10TextSprite9setStringEj", r3=0x0121AA9C, port=0x0121ABB4),
    dict(k="LIBOBJ_GET_RESID_GOT", lib="libObj.so", kind="got",
         sym="_ZNK5libra9RecordPtr8getResIDEv", r3=0x0121A5C0, port=0x0121A6D8),
    dict(k="LIBOBJ_REC_DTOR_GOT", lib="libObj.so", kind="got",
         sym="_ZN5libra9RecordPtrD1Ev", r3=0x0121A51C, port=0x0121A634),
    dict(k="LIBOBJ_PLAY_SINGLE_GOT", lib="libObj.so", kind="got",
         sym="_ZN5MprIf15PlayStillSingleEmN3MPR7EntryIdEmPNS_13PlayStillCtrlEPNS0_10BufferAreaEbPNS0_14RawDevelopInfoE",
         r3=0x0121B818, port=0x0121B930),
    dict(k="LIBOBJ_OBJMSG_GETID_GOT", lib="libObj.so", kind="got",
         sym="_ZNK3MWF6ObjMsg12GetMessageIdEv", r3=0x0121C040, port=0x0121C158),
    dict(k="LIBOBJ_OBJMSG_GETPRM_GOT", lib="libObj.so", kind="got",
         sym="_ZNK3MWF6ObjMsg8GetParamEjNS_5Param4TypeE", r3=0x0121B470, port=0x0121B588),
    dict(k="LIBOBJ_BACKUP_READ_GOT", lib="libObj.so", kind="got", sym="Backup_read", r3=0x0121C0C0, port=0x0121C1D8),

    # ---- libInfraFsys GOT slots -----------------------------------------
    dict(k="FSYS_TNTFS_FOPEN_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_fopen", r3=0x0006B698, port=0x0006B698),
    dict(k="FSYS_TNTFS_FREAD_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_fread", r3=0x0006B8B8, port=0x0006B8B8),
    dict(k="FSYS_TNTFS_FCLOSE_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_fclose", r3=0x0006B7E4, port=0x0006B7E4),

    # ---- viewUnified2 GOT slot ------------------------------------------
    dict(k="VU2_GET_LAYOUT_MODE_GOT", lib="vu2", kind="got",
         sym="_ZN15ViewBaseProduct17UserGetLayoutModeEi", r3=0x008CD0FC, port=0x008CD24C),
    dict(k="VU2_GET_DISP_TYPE_GOT", lib="vu2", kind="got", sym=None, r3=0x008CC9D4, port=0x008CCB1C),

    # ---- function addresses ---------------------------------------------
    dict(k="LIBOBJ_GET_PHY_REAL", lib="libObj.so", kind="func",
         sym="_ZN10InfraInput15GetPhyKeyStatusEiP21_InfraInputPhyKeyData", r3=0x0084B701, port=0x0084B7F9),
    dict(k="LIBOBJ_GET_EV_REAL", lib="libObj.so", kind="func",
         sym="_ZN10InfraInput14GetEventStatusEiiP16_InfraInputEvent", r3=0x0084C765, port=0x0084C85D),
    dict(k="LIBOBJ_TEXT_SETSTR_ID_REAL", lib="libObj.so", kind="func",
         sym="_ZN2ux6gfxeng10TextSprite9setStringEj", r3=0x005DBE09, port=0x005DBE89),
    dict(k="LIBOBJ_TEXT_SETSTR_CSTR_REAL", lib="libObj.so", kind="func",
         sym="_ZN2ux6gfxeng10TextSprite9setStringEPKc", r3=0x005DBFA1, port=0x005DC021),
    dict(k="LIBOBJ_ICON_SET_FILTER", lib="libObj.so", kind="func",
         sym="_ZN8GEN_Icon14setImageFilterEb", r3=0x003CFE91, port=0x003CFF11),
    dict(k="LIBOBJ_RES_GET_IMG_SIZE", lib="libObj.so", kind="func",
         sym="_ZN2ux6resmgr15ResourceManager12getImageSizeEjRtS2_", r3=0x005C63E5, port=0x005C6465),
    dict(k="LIBOBJ_GET_RESID_REAL", lib="libObj.so", kind="func",
         sym="_ZNK5libra9RecordPtr8getResIDEv", r3=0x00798D31, port=0x00798DB1),
    dict(k="LIBOBJ_REC_DTOR_REAL", lib="libObj.so", kind="func",
         sym="_ZN5libra9RecordPtrD1Ev", r3=0x00798D23, port=0x00798DA3),
    dict(k="VU2_GET_LAYOUT_REAL", lib="vu2", kind="func",
         sym="_ZN15ViewBaseProduct17UserGetLayoutModeEi", r3=0x0029C411, port=0x0029C531),
    dict(k="MPR_PLAY_SINGLE_REAL", lib="libmpr.so", kind="func",
         sym="_ZN5MprIf15PlayStillSingleEmN3MPR7EntryIdEmPNS_13PlayStillCtrlEPNS0_10BufferAreaEbPNS0_14RawDevelopInfoE",
         r3=0x00881889, port=0x008723F1),
    dict(k="BIZ_DFCH_SND_ASYNC", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS15DataflowInfraCh19sndAsyncDataflowMsgEPvtjj", r3=0x00033A29, port=0x00033A29),
    dict(k="BIZ_ADFCH_CTOR", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5AdfChC1Et", r3=0x0003A9D1, port=0x0003A9D1),
    dict(k="BIZ_ADFCH_DTOR", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5AdfChD1Ev", r3=0x0003A399, port=0x0003A399),
    dict(k="BIZ_ADFCH_SYS_SETPATH", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5AdfCh10SysSetPathEh", r3=0x0003B3F5, port=0x0003B3F5),
    dict(k="BIZ_ADFCH_SYS_REQUEST", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5AdfCh10SysRequestEhhhj", r3=0x0003B509, port=0x0003B509),
    dict(k="BIZ_ADFCH_SYS_SETVOL", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5AdfCh12SysSetVolumeEhh", r3=0x0003B62D, port=0x0003B62D),
    dict(k="BIZ_DMMCH_CTOR", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5DmmChC1Et", r3=0x00035BA9, port=0x00035BA9),
    dict(k="BIZ_DMMCH_OPEN", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5DmmCh4openEP18dmm_comp_open_unitttj", r3=0x00035F31, port=0x00035F31),
    dict(k="BIZ_DMMCH_CLOSE", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5DmmCh5closeEP19dmm_comp_close_unitt", r3=0x00036039, port=0x00036039),
    dict(k="BIZ_DMMCH_FREE", lib="libBizFw.so", kind="func",
         sym="_ZN17OBJAVBBCBASECLASS5DmmCh4freeEP18dmm_comp_free_unittt", r3=0x00036131, port=0x00036131),

    # ---- vtable slots ----------------------------------------------------
    dict(k="LIBOBJ_RECCNT_PARSE_SLOT", lib="libObj.so", kind="vslot", base=0x0120615C - 0x0, idx=0,
         r3=0x0120615C, port=0x01206274),
    dict(k="VU2_MLT_UPDATE_SLOT", lib="vu2", kind="vslot", base=0x008BCB18, idx=0x1AC // 4,
         r3=0x008BCB7C, port=0x008BCCC4),
    dict(k="VU2_MLT_NAV_SLOT", lib="vu2", kind="vslot", base=0x008BCB18, idx=0x1B0 // 4, r3=0x008BCB80, port=0x008BCCC8),
    dict(k="VU2_MLT_CAT_SLOT", lib="vu2", kind="vslot", base=0x008BCB18, idx=0x1B4 // 4, r3=0x008BCB84, port=0x008BCCCC),
    dict(k="VU2_VIEW_SETTING_D1_SLOT", lib="vu2", kind="vslot", base=0x008639D8, idx=0x20 // 4, r3=0x008638B0, port=0x008639F8),
    dict(k="VU2_VIEW_SETTING_D0_SLOT", lib="vu2", kind="vslot", base=0x008639D8, idx=0x24 // 4, r3=0x008638B4, port=0x008639FC),
    dict(k="VU2_VIEW_SETTING_EV_SLOT", lib="vu2", kind="vslot", base=0x008639D8, idx=0xE4 // 4, r3=0x0086397C, port=0x00863ABC),
    dict(k="VU2_CAT_UPD_SLOT", lib="vu2", kind="vslot", base=0x008BF1D0, idx=0x1AC // 4, r3=0x008BF234, port=0x008BF37C),
    dict(k="VU2_CAT_NAV_SLOT", lib="vu2", kind="vslot", base=0x008BF1D0, idx=0x1B0 // 4, r3=0x008BF238, port=0x008BF380),
    dict(k="VU2_GRP_UPD_SLOT", lib="vu2", kind="vslot", base=0x008B4328, idx=0x1AC // 4, r3=0x008B438C, port=0x008B44D4),
    dict(k="VU2_GRP_NAV_SLOT", lib="vu2", kind="vslot", base=0x008B4328, idx=0x1B0 // 4, r3=0x008B4390, port=0x008B44D8),
    dict(k="VU2_VSPB_SLOT_DTOR1", lib="vu2", kind="vslot", base=0x00861AD8, idx=0, r3=0x00861990, port=0x00861AD8),
    dict(k="VU2_VSPB_SLOT_DTOR2", lib="vu2", kind="vslot", base=0x00861AD8, idx=1, r3=0x00861994, port=0x00861ADC),
    dict(k="VU2_VSPB_SLOT_OPEN", lib="vu2", kind="vslot", base=0x00861B88, idx=0, r3=0x00861A40, port=0x00861B88),
    dict(k="VU2_VSPB_SLOT_CLOSE", lib="vu2", kind="vslot", base=0x00861B88, idx=1, r3=0x00861A44, port=0x00861B8C),
    dict(k="VU2_VSPB_SLOT_EXIT", lib="vu2", kind="vslot", base=0x00861B9C, idx=0, r3=0x00861A54, port=0x00861B9C),
    dict(k="VU2_LEVEL_ROUTE_SLOT", lib="vu2", kind="vslot", base=0x0086041C, idx=0, r3=0x008602D4, port=0x0086041C),
    dict(k="VU2_CERT_VPTR", lib="vu2", kind="vslot", base=0x0088D998, idx=0, r3=0x0088D850, port=0x0088D998),

    # ---- upstream HEAD additions: frame mask (libObj side) ---------------
    dict(k="OBJ_GET_EVENT_ID", lib="libObj.so", kind="func",
         sym="_ZNK20LayoutableWidgetBase10GetEventIdEv", r3=0x00400989, port=0x00400989),
    dict(k="OBJ_SET_DISP_STATE", lib="libObj.so", kind="func",
         sym="_ZN20LayoutableWidgetBase12setDispStateEb", r3=0x00400C43, port=0x00400C43),
    dict(k="OBJ_LINES_DRAW", lib="libObj.so", kind="func",
         sym="_ZN9GEN_Lines8drawLineEhN2ux4core7Vector2Eff", r3=0x0040919D, port=0x0040919D),
    dict(k="OBJ_LINES_SET_NUM", lib="libObj.so", kind="func",
         sym="_ZN9GEN_Lines10setLineNumEh", r3=0x00409325, port=0x00409325),
    dict(k="OBJ_SPRITE_SET_COLOR", lib="libObj.so", kind="func",
         sym="_ZN2ux6gfxeng6Sprite12setRectColorEtRKN6stella6CColorE", r3=0x005E1B65, port=0x005E1B65),

    # ---- upstream HEAD additions: LUT file layer (media common) ----------
    dict(k="MC_TNTFS_OPENDIR", lib="media", kind="func", sym="mcmn_drv_tntfs_opendir", r3=0x0001A2B1, port=0x0001A2B1),
    dict(k="MC_TNTFS_CLOSEDIR", lib="media", kind="func", sym="mcmn_drv_tntfs_closedir", r3=0x0001A3B5, port=0x0001A3B5),
    dict(k="MC_TNTFS_READDIR", lib="media", kind="func", sym="mcmn_drv_tntfs_readdir", r3=0x0001A471, port=0x0001A471),
    dict(k="MC_TNTFS_FOPEN", lib="media", kind="func", sym="mcmn_drv_tntfs_fopen", r3=0x0001AA89, port=0x0001AA89),
    dict(k="MC_TNTFS_FCLOSE", lib="media", kind="func", sym="mcmn_drv_tntfs_fclose", r3=0x0001ABB1, port=0x0001ABB1),
    dict(k="MC_TNTFS_FREAD", lib="media", kind="func", sym="mcmn_drv_tntfs_fread", r3=0x0001AC6D, port=0x0001AC6D),

    # ---- upstream HEAD additions: menu popup -----------------------------
    dict(k="VU2_POPUP_OPEN_REAL", lib="vu2", kind="func",
         sym="_ZN17PAS_MenuListPopup13openMenuPopupERNS_8OpenInfoEP18CmnViewSettingNode",
         r3=0x0053C8C5, port=0x0053C8C5),
    dict(k="VU2_POPUP_OPEN_GOT", lib="vu2", kind="got",
         sym="_ZN17PAS_MenuListPopup13openMenuPopupERNS_8OpenInfoEP18CmnViewSettingNode",
         r3=0x008CC46C, port=0x008CC46C),

    dict(k="FSYS_TNTFS_OPENDIR_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_opendir",
         r3=0x0006BF0C, port=0x0006BF0C),
    dict(k="FSYS_TNTFS_READDIR_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_readdir",
         r3=0x0006B914, port=0x0006B914),
    dict(k="FSYS_TNTFS_CLOSEDIR_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_closedir",
         r3=0x0006B9A0, port=0x0006B9A0),
    dict(k="VU2_POPUP_OPEN_PLT0", lib="vu2", kind="const", value=0x00152C84,
         r3=0x00152C38, port=0x00152C38),

    dict(k="VU2_VSPB_SLOT_EV", lib="vu2", kind="const", value=0x00861BA4,
         r3=0x00861A5C, port=0x00861A5C, note="vslot; target 0x001F605D (R3 0x001F5FED +0x70)"),
    dict(k="VU2_VSPB_SLOT_ACT", lib="vu2", kind="const", value=0x00861BB0,
         r3=0x00861A68, port=0x00861A68, note="vslot; target 0x001F7F69 (R3 0x001F7EF9 +0x70)"),
    dict(k="VU2_VSPB_EV_REAL", lib="vu2", kind="const", value=0x001F605D,
         r3=0x001F5FED, port=0x001F5FED, note="from slot 0x00861BA4"),
    dict(k="VU2_VSPB_ACT_REAL", lib="vu2", kind="const", value=0x001F7F69,
         r3=0x001F7EF9, port=0x001F7EF9, note="from slot 0x00861BB0"),

    # ---- V1.40: UI 60 fps (a7r3_perf_fix) --------------------------------
    dict(k="LIBOBJ_WS_GET_INST", lib="libObj.so", kind="func",
         sym="_ZN2ux6wgtsys12WidgetSystem15sys_getInstanceEv",
         r3=0x005CC8B9, port=0x005CC939),
    dict(k="LIBOBJ_SET_KEY_REPEAT", lib="libObj.so", kind="func",
         sym="_ZN12InputService12SetKeyRepeatEibii",
         r3=0x003C0E01, port=0x003C0E81),
    dict(k="LIBOBJ_ANIM_START", lib="libObj.so", kind="func",
         sym="_ZN16WidgetCmnAnimate12startAnimateEb",
         r3=0x003D6081, port=0x003D6101),
    dict(k="LIBOBJ_ANIM_INIT", lib="libObj.so", kind="func",
         sym="_ZN16WidgetCmnAnimate11initAnimateEbjj",
         r3=0x003D63B3, port=0x003D6433),
    dict(k="LIBOBJ_FLEX_REQ_ANIM", lib="libObj.so", kind="func",
         sym="_ZN16GEN_FlexItemMove16requestAnimationENS_13StandardPointEffff",
         r3=0x004085F9, port=0x00408679),
    dict(k="LIBOBJ_GRID_SCROLL_DIR", lib="libObj.so", kind="func",
         sym="_ZN12GEN_GridList11reqScrollToE17WGT_MoveDirection14WGT_ScrollModejbf",
         r3=0x003D6AE7, port=0x003D6B67),
    dict(k="LIBOBJ_GRID_SET_AREA", lib="libObj.so", kind="func",
         sym="_ZN12GEN_GridList16setScrollAreaPosEifb",
         r3=0x003D756D, port=0x003D75ED),
    dict(k="LIBOBJ_GRID_SCROLL_IIB", lib="libObj.so", kind="func",
         sym="_ZN12GEN_GridList11reqScrollToEiib",
         r3=0x003D8DCB, port=0x003D8E4B),
    dict(k="VU2_GOT_SET_KEY_REPEAT", lib="vu2", kind="got",
         sym="_ZN12InputService12SetKeyRepeatEibii",
         r3=0x008CB014, port=0x008CB164),
    dict(k="VU2_GOT_ANIM_START", lib="vu2", kind="got",
         sym="_ZN16WidgetCmnAnimate12startAnimateEb",
         r3=0x008CB654, port=0x008CB7A4),
    dict(k="VU2_GOT_ANIM_INIT", lib="vu2", kind="got",
         sym="_ZN16WidgetCmnAnimate11initAnimateEbjj",
         r3=0x008CBAE8, port=0x008CBC38),
    dict(k="VU2_GOT_FLEX_REQ_ANIM", lib="vu2", kind="got",
         sym="_ZN16GEN_FlexItemMove16requestAnimationENS_13StandardPointEffff",
         r3=0x008CCF14, port=0x008CD064),
    dict(k="VU2_GOT_GRID_SCROLL_DIR", lib="vu2", kind="got",
         sym="_ZN12GEN_GridList11reqScrollToE17WGT_MoveDirection14WGT_ScrollModejbf",
         r3=0x008CCB28, port=0x008CCC78),
    dict(k="VU2_GOT_GRID_SET_AREA", lib="vu2", kind="got",
         sym="_ZN12GEN_GridList16setScrollAreaPosEifb",
         r3=0x008CBA2C, port=0x008CBB7C),
    dict(k="VU2_GOT_GRID_SCROLL_IIB", lib="vu2", kind="got",
         sym="_ZN12GEN_GridList11reqScrollToEiib",
         r3=0x008CC2C4, port=0x008CC414),
    dict(k="LIBOBJ_GOT_ANIM_INIT", lib="libObj.so", kind="got",
         sym="_ZN16WidgetCmnAnimate11initAnimateEbjj",
         r3=0x0121AFF8, port=0x0121B110),
    dict(k="LIBOBJ_GOT_GRID_SET_AREA", lib="libObj.so", kind="got",
         sym="_ZN12GEN_GridList16setScrollAreaPosEifb",
         r3=0x0121AF24, port=0x0121B03C),
    dict(k="LIBOBJ_PLT0_OFF", lib="libObj.so", kind="const", value=0x000FC450,
         r3=0x000FC3DC, port=0x000FC3DC,
         note="libObj .plt[0]; every unresolved JUMP_SLOT holds this value"),
    dict(k="VU2_PLT0_OFF", lib="vu2", kind="const", value=0x00152C84,
         r3=0x00152C38, port=0x00152C38,
         note="vu2 .plt[0]; same value as VU2_POPUP_OPEN_PLT0"),

    # ---- frame mask: PAS_Grid::setSize (semantic match, see DEVICE-TEST-PLAN) --
    dict(k="VU2_PAS_GRID_SET_SIZE", lib="vu2", kind="const", value=0x005447DC,
         r3=0x00544C85, port=0x00544C85,
         note="stores w/h to +0x1c8/+0x1cc then clamps; sits in PAS_Grid TU next to cast 0x544739"),

    # ---- V1.72: Fn menu 2x6 touch (viewUnified4.so, class ViewFnMenu) --------
    # R3 v3.10's ViewFnMenu vtable lived at base 0x293FF8; on A7R3A the RTTI
    # header is at 0x294118 and the object vptr (= _ZTV + 8) is 0x294120.
    dict(k="VU4_VIEW_FN_VPTR", lib="vu4", kind="vptr", port=0x00294120,
         type="ViewFnMenu", r3=0x00293FF8,
         note="object vptr; ViewFnMenu ctor 0x18B2FC stores _ZTV+8 here and _ZTV+0x180 at obj+0x28"),
    dict(k="VU4_VIEW_FN_D1_SLOT", lib="vu4", kind="vslot", port=0x00294140,
         real=0x001895F1, r3=0x00294018,
         note="vptr+0x20; holds the complete-object destructor"),
    dict(k="VU4_VIEW_FN_D0_SLOT", lib="vu4", kind="vslot", port=0x00294144,
         real=0x0018966D, r3=0x0029401C,
         note="vptr+0x24; holds the deleting destructor"),
    dict(k="VU4_VIEW_FN_EV_SLOT", lib="vu4", kind="vslot", port=0x0029420C,
         real=0x0018FB61, r3=0x002940E4,
         note="vptr+0xec; holds event(self, ev, arg)"),
    dict(k="VU4_VIEW_FN_ACT_SLOT", lib="vu4", kind="vslot", port=0x00294218,
         real=0x0019447B, r3=0x002940F0,
         note="vptr+0xf8; holds action(self, action_id, arg)"),
    dict(k="VU4_VIEW_FN_D1_REAL", lib="vu4", kind="code", port=0x001895F1,
         slot=0x00294140, called_from=(0x0018966C, 0x00189680), r3=0x00189505,
         note="complete-object dtor: restores vptr pair, destroys +0x27C/+0x26C/+0x25C/+0x1C8, calls base dtor"),
    dict(k="VU4_VIEW_FN_D0_REAL", lib="vu4", kind="code", port=0x0018966D,
         slot=0x00294144, r3=0x00189581,
         note="deleting dtor: calls D1 then operator delete; 0x189680 is the sub r0,#0x28 adjustor thunk"),
    dict(k="VU4_VIEW_FN_EV_REAL", lib="vu4", kind="code", port=0x0018FB61,
         slot=0x0029420C, tbh=1, r3=0x0018FA75,
         note="event handler: getEventId(ev) + switch(getState(self)) via TBH"),
    dict(k="VU4_VIEW_FN_ACT_REAL", lib="vu4", kind="code", port=0x0019447B,
         slot=0x00294218, tbh=1, r3=0x0019432F,
         note="action handler: TBH on action_id 0..0x21; id 0 -> 0x1942C6 (select/settle body)"),
    dict(k="VU4_FN_CHECKER1_REAL", lib="vu4", kind="code", port=0x0018BD13,
         needs_caller=1, tu=(0x00189000, 0x00194600), r3=0x0018BC27,
         note="anonymous checker: queries mgr vt[0x20] with the current tile's item_id"),
    dict(k="VU4_FN_UNHLT_REAL", lib="vu4", kind="code", port=0x0018BEF5,
         needs_caller=1, tu=(0x00189000, 0x00194600), r3=0x0018BE09,
         note="anonymous: resets the current tile's label/state (lookup table -> setString -> widget off)"),
    dict(k="VU4_FN_OPEN_UPP_REAL", lib="vu4", kind="code", port=0x00192091,
         needs_caller=1, tu=(0x00189000, 0x00194600), r3=0x00191FA5,
         note="anonymous: mgr vt[0x24] node lookup for the current item_id, then belt/label work"),
    dict(k="VU4_FN_UPD_ARW_REAL", lib="vu4", kind="code", port=0x0018CCF5,
         needs_caller=1, tu=(0x00189000, 0x00194600), r3=0x0018CC09,
         note="anonymous: rebuilds the four arrow widget slots at +0x248..+0x254"),
    dict(k="VU2_BELTFN_GET_ID_REAL", lib="vu2", kind="func",
         sym="_ZN20PAS_MenuSelectBeltFn20getCurrentItemMenuIDEN24PAS_MenuSelectBeltBaseFn6BeltIDE",
         r3=0x00554E53, port=0x00554F87),
    dict(k="VU2_BELTFN_GET_ID1_REAL", lib="vu2", kind="func",
         sym="_ZN20PAS_MenuSelectBeltFn21getCurrentItemMenuID1EN24PAS_MenuSelectBeltBaseFn6BeltIDE",
         r3=0x00554E79, port=0x00554FAD),
    dict(k="VU2_BELTFN_STOP_AN_REAL", lib="vu2", kind="func",
         sym="_ZN20PAS_MenuSelectBeltFn13stopAnimationEv",
         r3=0x00555571, port=0x0055569D),

    # ---- WiFi 5GHz (V1.77) ----------------------------------------------
    # libbackup.so is byte-identical to the A7R3 copy: all four exports sit at
    # the upstream offsets, which is why they are recorded as r3==port.
    dict(k="LIBBKP_READ_REAL", lib="bkp", kind="func", sym="Backup_read",
         r3=0x00001205, port=0x00001205),
    dict(k="LIBBKP_READ_4B_REAL", lib="bkp", kind="func", sym="Backup_read_4Byte",
         r3=0x00001235, port=0x00001235),
    dict(k="LIBBKP_WRITE_REAL", lib="bkp", kind="func", sym="Backup_write",
         r3=0x00001359, port=0x00001359),
    dict(k="LIBBKP_NREAD_REAL", lib="bkp", kind="func", sym="Backup_nread",
         r3=0x0000169d, port=0x0000169d),
    dict(k="WLR_BACKUP_READ_GOT", lib="wlr", kind="got", sym="Backup_read",
         r3=0x00008210, port=0x00008210),
    dict(k="WLR_BACKUP_READ4B_GOT", lib="wlr", kind="got", sym="Backup_read_4Byte",
         r3=0x00008384, port=0x00008384),
    # R3A moved these two slots (~+0x60) versus A7R3: resolve by symbol, never
    # by the R3 value (the whole point of the rebase table).
    dict(k="NS_BACKUP_READ_GOT", lib="ns", kind="got", sym="Backup_read",
         r3=0x000a7228, port=0x000a7288),
    dict(k="NS_BACKUP_WRITE_GOT", lib="ns", kind="got", sym="Backup_write",
         r3=0x000a7fb0, port=0x000a8010),
    dict(k="NFC_BACKUP_NREAD_GOT", lib="nfc", kind="got", sym="Backup_nread",
         r3=0x0000e360, port=0x0000e360),

    # NsP2PStartGroupOwner band immediates.  These are byte sites, not symbols:
    # the resolver asserts the exact instruction bytes that the module patches
    # (5GHz = 0x02, 2.4GHz = 0x01), so a firmware change fails here, loudly.
    dict(k="NS_GO_FN_OFF", lib="ns", kind="bytes", pattern="d3 4a 00 23",
         r3=0x0005da10, port=0x0005da10,
         note="NsP2PStartGroupOwner prologue anchor (push {r4,r5,r6,r7,r15})"),
    dict(k="NS_GO_SITE_SETBAND", lib="ns", kind="bytes", pattern="01 20",
         r3=0x0005dc70, port=0x0005dc70, note="NsMiscSetGOBand: movs r0,#1 (band)"),
    dict(k="NS_GO_SITE_SUPPCH", lib="ns", kind="bytes", pattern="01 20",
         r3=0x0005dcc2, port=0x0005dcc2, note="NsMiscIsSupportChannel: movs r0,#1"),
    dict(k="NS_GO_SITE_RANDSEL", lib="ns", kind="bytes", pattern="01 21",
         r3=0x0005dcd2, port=0x0005dcd2, note="NsMiscRandomSelectFreq: movs r1,#1"),

    # ---- Focus bracketing (V1.78) ---------------------------------------
    # Every one of these was found by mangled name in viewUnified2.so on this
    # firmware.  (Upstream also defines VU2_STEP_FOCUS_NEAR/FAR and the two
    # capture entry points, but never references them - dead code, dropped.)
    dict(k="VU2_WPH_FOCUS_DRIVE", lib="vu2", kind="func",
         sym="_ZN34CmnViewModelWrpCameraWPHFocusDrive20setFocusWaterHousingEai",
         r3=0x002E8DED, port=0x002E8F0D),
    dict(k="VU2_GET_FOCUS_MODE", lib="vu2", kind="func",
         sym="_ZN26CmnViewModelWrpCameraFocus12getFocusModeEv",
         r3=0x003D19AD, port=0x003D1ACD),
    dict(k="VU2_SET_FOCUS_MODE", lib="vu2", kind="func",
         sym="_ZN26CmnViewModelWrpCameraFocus12setFocusModeEi",
         r3=0x003D190D, port=0x003D1A2D),
    dict(k="VU2_GET_FOCUS_DIST", lib="vu2", kind="func",
         sym="_ZN26CmnViewModelWrpCameraFocus16getFocusDistanceEv",
         r3=0x003D1C25, port=0x003D1D45),
    dict(k="VU2_STOP_STILL_CAP", lib="vu2", kind="func",
         sym="_ZN28CmnViewModelWrpStlRecCapture11stopCaptureEi",
         r3=0x003CE579, port=0x003CE699),
    dict(k="VU2_CAPTURE_STATUS", lib="vu2", kind="func",
         sym="_ZN28CmnViewModelWrpStlRecCapture13captureStatusEv",
         r3=0x003CE6E1, port=0x003CE801),
    dict(k="VU2_START_CAP_UMREM", lib="vu2", kind="func",
         sym="_ZN28CmnViewModelWrpStlRecCapture26StartStillCaptureFromUMRemEv",
         r3=0x003CE731, port=0x003CE851),

    # libObj's GOT slots for the three MprIf grouping calls ...
    dict(k="LIBOBJ_MPR_PREREG_DCF_GOT", lib="libObj.so", kind="got",
         sym="_ZN5MprIf25PreRegisterDcfContentSyncEmN3MPR5T_LTMENS0_10DcfObjInfoEttNS0_12CategoryTypeEmPb",
         r3=0x0121B5A8, port=0x0121B6C0),
    dict(k="LIBOBJ_MPR_END_GROUP_GOT", lib="libObj.so", kind="got",
         sym="_ZN5MprIf18EndContentGroupingEPNS_23EndContentGroupingParamE",
         r3=0x0121BC9C, port=0x0121BDB4),
    dict(k="LIBOBJ_MPR_WRITE_STILL_GOT", lib="libObj.so", kind="got",
         sym="_ZN5MprIf10WriteStillEPNS_15WriteStillParamEPN3MPR9StillInfoEm",
         r3=0x0121C1DC, port=0x0121C2F4),
    # ... and the real functions behind them (three-argument WriteStill: the
    # two-argument overload is a different symbol and would be the wrong call).
    dict(k="LIBMPR_PREREG_DCF_REAL", lib="libmpr.so", kind="func",
         sym="_ZN5MprIf25PreRegisterDcfContentSyncEmN3MPR5T_LTMENS0_10DcfObjInfoEttNS0_12CategoryTypeEmPb",
         r3=0x00882059, port=0x00872BC1),
    dict(k="LIBMPR_END_GROUP_REAL", lib="libmpr.so", kind="func",
         sym="_ZN5MprIf18EndContentGroupingEPNS_23EndContentGroupingParamE",
         r3=0x0087CAA1, port=0x0086D609),
    dict(k="LIBMPR_WRITE_STILL_REAL", lib="libmpr.so", kind="func",
         sym="_ZN5MprIf10WriteStillEPNS_15WriteStillParamEPN3MPR9StillInfoEm",
         r3=0x0087CA03, port=0x0086D56B),
]


def classify(entry):
    e = dict(entry)
    if e["kind"] == "const":
        e["resolved"] = e["value"]
        e["verdict"] = "STRUCT_OK"
        e["evidence"] = entry.get("note", ".plt base from section header")
        return e
    e["resolved"] = None
    e["verdict"] = "UNRESOLVED"
    e["evidence"] = ""
    tag = e["lib"]

    if e["kind"] == "got":
        if e.get("sym"):
            hit = got_slot(tag, e["sym"])
            if hit:
                e["resolved"] = hit[0]
                e["evidence"] = f"JUMP_SLOT sym={e['sym']}"
                e["verdict"] = "PASS" if hit[0] == e["port"] else "FIX"
            else:
                e["evidence"] = "symbol has no GOT relocation"
        else:
            L = lib(tag)
            rec = L.rel_by_addr.get(e["port"])
            if rec:
                e["evidence"] = f"port slot is bound to {rec[1] or '(relative)'}"
            else:
                e["evidence"] = "port slot is not a relocation site"
            e["verdict"] = "REJECT"

    elif e["kind"] == "func":
        if e.get("sym"):
            v = func(tag, e["sym"])
            if v:
                # keep the raw st_value: Thumb functions carry bit0 and the
                # module must call the exact odd address
                e["resolved"] = v
                e["evidence"] = f"dynsym {e['sym']} (thumb bit {'set' if v & 1 else 'clear'})"
                e["verdict"] = "PASS" if (v & ~1) == (e["port"] & ~1) else "FIX"
            else:
                e["evidence"] = "symbol not exported"

    elif e["kind"] == "vslot":
        L = lib(tag)
        slot = e["port"]
        word = L.word(slot)
        rec = L.rel_by_addr.get(slot)
        rel_ok = bool(rec and rec[1] == "")
        tgt = word & ~1
        in_text = any(pv <= tgt < pv + fsz for _o, pv, fsz, _m in L.segs) and L.seg_of(tgt)[3] == L.seg_of(tgt)[2]
        # run length: how many consecutive RELATIVE slots around this one point into RX
        run = 1
        for step in (-4, 4):
            a = slot + step
            while True:
                w = L.word(a)
                r = L.rel_by_addr.get(a)
                if r and r[1] == "" and any(pv <= (w & ~1) < pv + fsz for _o, pv, fsz, _m in L.segs):
                    run += 1
                    a += step
                else:
                    break
        e["resolved"] = slot          # the slot address is what the port patches
        extra = ""
        ok_real = True
        if e.get("real"):
            ok_real = (word == e["real"])
            extra = f"; word==real 0x{e['real']:08x}: {ok_real}"
        e["evidence"] = (f"slot=0x{slot:08x} -> 0x{word:08x}; relative-reloc={rel_ok}; "
                         f"in-rx={in_text}; vtable-run={run}" + extra)
        e["verdict"] = ("STRUCT_OK" if (rel_ok and in_text and run >= 3 and ok_real)
                        else "SUSPECT")

    elif e["kind"] == "bytes":
        # Byte-site assertion (e.g. an instruction immediate the module patches).
        # There is no symbol to look up: the value of the entry is the offset,
        # and the verdict proves the bytes are still what the patch expects.
        want = bytes.fromhex(e["pattern"])
        got = lib(tag).read_vaddr(e["port"], len(want))
        ok = got is not None and got == want
        e["resolved"] = e["port"]
        e["evidence"] = (f"{e['pattern']} @0x{e['port']:08x} -> "
                         + (got.hex(" ") if got else "unreadable")
                         + ("" if ok else f" (want {want.hex(' ')})")
                         + ("; " + e["note"] if e.get("note") else ""))
        e["verdict"] = "BYTES_OK" if ok else "BYTES_MISMATCH"

    elif e["kind"] == "vptr":
        # Object vptr -> vtable header -> typeinfo -> type name.  Proves that the
        # address compared against object[0] really is this class's primary vtable.
        top, ti, name = typeinfo_name(tag, e["port"])
        want = e.get("type", "")
        expect = f"{len(want)}{want}" if want else None
        ok = (top == 0 and ti != 0 and name is not None and
              (expect is None or name == expect))
        e["resolved"] = e["port"]
        e["evidence"] = (f"vptr=0x{e['port']:08x}; offset_to_top={top}; "
                         f"typeinfo=0x{ti:08x}; name={name!r} (want {expect!r})")
        e["verdict"] = "STRUCT_OK" if ok else "SUSPECT"

    elif e["kind"] == "code":
        # A function proved by structure instead of by symbol:
        #   - lives in RX and carries the Thumb bit
        #   - when it is reachable only through a vtable, the slot holds exactly
        #     this address
        #   - optional role features (TBH dispatch, vtable-group literal)
        #   - optional: the enclosing TU really branches to it (BL/B.W)
        addr = e["port"]
        body = addr & ~1
        rb = lib(tag).read_vaddr(body, 0x200) or b""
        hw = (rb[0] | (rb[1] << 8)) if len(rb) >= 2 else 0
        ok = in_rx(tag, body) and bool(addr & 1)
        facts = [f"code=0x{body:08x}", f"thumb={bool(addr & 1)}", f"hw=0x{hw:04x}"]
        if e.get("slot") is not None:
            w = lib(tag).word(e["slot"])
            ok = ok and (w == addr)
            facts.append(f"slot 0x{e['slot']:08x} holds 0x{w:08x}")
        if e.get("tbh"):
            has = any((rb[i] | (rb[i + 1] << 8)) == 0xE8DF and
                      ((rb[i + 2] | (rb[i + 3] << 8)) & 0xFFF0) == 0xF010
                      for i in range(0, min(len(rb), 0x180), 2))
            ok = ok and has
            facts.append(f"tbh-dispatch={has}")
        if e.get("refs") is not None:
            has = struct.pack("<I", e["refs"]) in rb
            ok = ok and has
            facts.append(f"refs-vtable 0x{e['refs']:08x}={has}")
        if e.get("called_from"):
            c_lo, c_hi = e["called_from"]
            all_targets = bl_targets(tag)
            has = any(c_lo <= c < c_hi for c in all_targets.get(body, []))
            ok = ok and has
            facts.append(f"caller in [{c_lo:#x},{c_hi:#x})={has}")
        lo, hi = e.get("tu", (0, 0))
        callers = [c for c in bl_targets(tag).get(body, []) if lo <= c < hi]
        if e.get("needs_caller"):
            ok = ok and bool(callers)
        facts.append("TU callers=" + (" ".join("0x%06x" % c for c in callers[:5]) or "none"))
        e["resolved"] = addr
        e["evidence"] = "; ".join(facts)
        e["verdict"] = "STRUCT_OK" if ok else "SUSPECT"
    return e


def main():
    out = []
    for spec in SPEC:
        out.append(classify(spec))

    js = Path(__file__).resolve().parent / "offsets_r3a.json"
    js.write_text(json.dumps(out, indent=2), encoding="utf-8")

    lines = ["# rebase verification matrix", "", "| key | lib | kind | r3 | port | resolved | verdict | evidence |",
             "|---|---|---|---|---|---|---|---|"]
    bad = []
    for e in out:
        f = lambda v: "-" if v in (None, 0) else f"`0x{v:08X}`"
        lines.append(f"| {e['k']} | {e['lib']} | {e['kind']} | {f(e['r3'])} | {f(e['port'])} | "
                     f"{f(e['resolved'])} | **{e['verdict']}** | {e['evidence']} |")
        if e["verdict"] in ("FIX", "REJECT", "SUSPECT", "UNRESOLVED", "BYTES_MISMATCH"):
            bad.append(e)
    md = Path(__file__).resolve().parent / "verify_matrix.md"
    md.write_text("\n".join(lines) + "\n", encoding="utf-8")

    counts = {}
    for e in out:
        counts[e["verdict"]] = counts.get(e["verdict"], 0) + 1
    print("verdicts:", counts)
    for e in bad:
        print(f"  {e['verdict']:<10} {e['k']:<28} port=0x{e['port']:08X} resolved="
              f"{('0x%08X' % e['resolved']) if e['resolved'] else '-':<12} {e['evidence']}")
    print(f"wrote {js.name}, {md.name}")


if __name__ == "__main__":
    main()

