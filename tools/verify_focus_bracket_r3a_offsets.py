#!/usr/bin/env python3
"""Read-only verification of the A7R3A focus-bracket RE offset table.

Compares the R3 v3.10 addresses used by src/modules/a7r3_focus_bracket.c on
R3 main with the matching A7R3A fw1.00 dynamic symbols/GOT slots.  Requires
pyelftools (see tools/README.md) and the A7R3A firmware copies in
build/fw_r3a/.  It never opens a camera or modifies any binary.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FW = ROOT / "build" / "fw_r3a"
sys.path.insert(0, str(ROOT / "tools"))
try:
    from rebase import Lib
except ModuleNotFoundError as exc:  # pragma: no cover
    print("missing dependency:", exc, "- put pyelftools on PYTHONPATH", file=sys.stderr)
    raise SystemExit(2)

# R3 v3.10 offset -> (A7R3A fw1.00 offset, exact dynamic symbol name).
# These symbols are the ones actually bound/used by origin/main's
# a7r3_focus_bracket.c (seven viewUnified2 function pointers).
VU2_FUNCS = {
    0x002E8DED: (0x002E8F0D, "_ZN34CmnViewModelWrpCameraWPHFocusDrive20setFocusWaterHousingEai"),
    0x003D19AD: (0x003D1ACD, "_ZN26CmnViewModelWrpCameraFocus12getFocusModeEv"),
    0x003D190D: (0x003D1A2D, "_ZN26CmnViewModelWrpCameraFocus12setFocusModeEi"),
    0x003D1C25: (0x003D1D45, "_ZN26CmnViewModelWrpCameraFocus16getFocusDistanceEv"),
    0x003CE3F1: (0x003CE511, "_ZN28CmnViewModelWrpStlRecCapture17startStillCaptureEi"),
    0x003CE43F: (0x003CE55F, "_ZN28CmnViewModelWrpStlRecCapture12sircsCaptureEv"),
    0x003CE579: (0x003CE699, "_ZN28CmnViewModelWrpStlRecCapture11stopCaptureEi"),
    0x003CE6E1: (0x003CE801, "_ZN28CmnViewModelWrpStlRecCapture13captureStatusEv"),
    0x003CE731: (0x003CE851, "_ZN28CmnViewModelWrpStlRecCapture26StartStillCaptureFromUMRemEv"),
}

# R3 offsets for the five libmpr Thumb entry points -> A7R3A addresses/names.
# PreRegisterDcfContentSync must be the overload with MPR::CategoryType and
# unsigned long (the other overload without CategoryType is NOT the R3 one).
LIBMPR_FUNCS = {
    0x00882059: (0x00872BC1, "_ZN5MprIf25PreRegisterDcfContentSyncEmN3MPR5T_LTMENS0_10DcfObjInfoEttNS0_12CategoryTypeEmPb"),
    0x0087CAA1: (0x0086D609, "_ZN5MprIf18EndContentGroupingEPNS_23EndContentGroupingParamE"),
    0x0087CA03: (0x0086D56B, "_ZN5MprIf10WriteStillEPNS_15WriteStillParamEPN3MPR9StillInfoEm"),
    0x0087C985: (0x0086D4ED, "_ZN5MprIf11EncodeStillEPNS_16EncodeStillParamE"),
    0x0087CADD: (0x0086D645, "_ZN5MprIf19MakeWriteStillImageEPNS_20WriteStillImageParamEPN3MPR9StillInfoE"),
}

# R3 libObj GOT slot -> (A7R3A slot, imported symbol name).
LIBOBJ_GOTS = {
    0x0121B5A8: (0x0121B6C0, "_ZN5MprIf25PreRegisterDcfContentSyncEmN3MPR5T_LTMENS0_10DcfObjInfoEttNS0_12CategoryTypeEmPb"),
    0x0121BC9C: (0x0121BDB4, "_ZN5MprIf18EndContentGroupingEPNS_23EndContentGroupingParamE"),
    0x0121C1DC: (0x0121C2F4, "_ZN5MprIf10WriteStillEPNS_15WriteStillParamEPN3MPR9StillInfoEm"),
    0x0121A6E0: (0x0121A7F8, "_ZN5MprIf11EncodeStillEPNS_16EncodeStillParamE"),
    0x0121C3B8: (0x0121C4D0, "_ZN5MprIf19MakeWriteStillImageEPNS_20WriteStillImageParamEPN3MPR9StillInfoE"),
}

R3_PLT0 = 0x000FC3DC
R3A_PLT0 = 0x000FC450


def main() -> int:
    vu2 = Lib(str(FW / "viewUnified2.so"))
    mpr = Lib(str(FW / "libmpr.so"))
    obj = Lib(str(FW / "libObj.so"))

    def func_at(lib: Lib, addr: int) -> tuple[str, int] | None:
        best = None
        for s in lib.syms:
            if s["st_info"]["type"] != "STT_FUNC" or not s["st_value"] or not s.name:
                continue
            if s["st_value"] == addr:
                return s.name, s["st_size"]
        return best

    errors = 0
    print("== viewUnified2.so ==")
    for r3, (r3a, name) in sorted(VU2_FUNCS.items()):
        got = func_at(vu2, r3a)
        ok = got is not None and got[0] == name and r3a - r3 == 0x120
        print(f"{'OK ' if ok else 'BAD'} 0x{r3:08x} -> 0x{r3a:08x} delta=0x{r3a-r3:x} "
              f"{'size='+str(got[1]) if got else 'MISSING'} {name}")
        errors += 0 if ok else 1

    print("== libmpr.so ==")
    for r3, (r3a, name) in sorted(LIBMPR_FUNCS.items()):
        got = func_at(mpr, r3a)
        ok = got is not None and got[0] == name and r3a - r3 == -0xF498
        print(f"{'OK ' if ok else 'BAD'} 0x{r3:08x} -> 0x{r3a:08x} delta={r3a-r3:+#x} "
              f"{'size='+str(got[1]) if got else 'MISSING'} {name}")
        errors += 0 if ok else 1

    print("== libObj.so GOT ==")
    for r3, (r3a, name) in sorted(LIBOBJ_GOTS.items()):
        rec = obj.rel_by_addr.get(r3a)
        ok = rec is not None and rec[1] == name and r3a - r3 == 0x118
        addend = rec[2] if rec else None
        ok = ok and addend == R3A_PLT0
        print(f"{'OK ' if ok else 'BAD'} 0x{r3:08x} -> 0x{r3a:08x} delta={r3a-r3:+#x} "
              f"addend={hex(addend) if addend is not None else None} {rec[1] if rec else 'MISSING'}")
        errors += 0 if ok else 1

    # Cross-check the PLT0 constant used by the local port and the R3->R3A delta.
    hdr = (ROOT / "include" / "a7r3a_offsets.h").read_text(encoding="utf-8")
    m = re.search(r"#define\s+LIBOBJ_PLT0_OFF\s+(0x[0-9A-Fa-f]+)", hdr)
    hdr_plt0 = int(m.group(1), 16) if m else None
    ok = hdr_plt0 == R3A_PLT0 and R3A_PLT0 - R3_PLT0 == 0x74
    print(f"{'OK ' if ok else 'BAD'} LIBOBJ_PLT0_OFF R3=0x{R3_PLT0:x} -> header=0x{hdr_plt0:x} "
          f"(delta=+0x{R3A_PLT0-R3_PLT0:x})")
    errors += 0 if ok else 1

    print(f"\n{'PASS' if errors == 0 else 'FAIL'}: {len(VU2_FUNCS)} viewUnified2, "
          f"{len(LIBMPR_FUNCS)} libmpr, {len(LIBOBJ_GOTS)} libObj GOT checks; errors={errors}")
    return 0 if errors == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
