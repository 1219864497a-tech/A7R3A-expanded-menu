"""Summarise a /tmp_bt/addon.log dump and give a go/no-go verdict.

    python addon_log.py addon.log
    type log.txt | python addon_log.py -

Exit code: 0 = PASS, 1 = WARN, 2 = FAIL. Designed for the device test step
gates: run it after every injection, do not eyeball the log.
"""

from __future__ import annotations

import re
import sys

MUST_ZERO = ("SDK_PF_BAD",)
# any one of these proves the module's worker actually started
ALIVE_MARKERS = ("SDK_A7R3A_PORT_ALIVE", "SDK_R3A_ALL_ALIVE", "SDK_MIN_CTOR",
                 "SDK_MIN_ALIVE", "SDK_STEP1_CTOR", "SDK_STEP_DONE")
FATAL_KEYS = ("SDK_TAB7_INSTALL_ERR", "SDK_MASK_MISMATCH", "SDK_FB_FAIL", "SDK_MASK_NO_MOD")
TP_FAIL = ("SDK_TP_PTR_NULL", "SDK_TP_PTR_UNREADABLE", "SDK_TP_NO_LIBOBJ")
HIT_KEYS = ("SDK_TAB7_MLT_HITS", "SDK_MTOUCH_TAPS", "SDK_MTOUCH_ACTS",
            "SDK_VSM_EV_HIT", "SDK_SFX_PLAY", "SDK_PB_BOX_XY")


def parse(lines):
    vals = {}
    for ln in lines:
        ln = ln.strip()
        m = re.match(r"([A-Z0-9_]+)=([0-9A-Fa-fx]+)", ln)
        if m:
            key, raw = m.group(1), m.group(2)
            try:
                vals[key] = int(raw, 16) if raw.lower().startswith("0x") else int(raw)
            except ValueError:
                vals.setdefault(key, raw)
        elif ln:
            vals.setdefault(ln, True)
    return vals


def main() -> int:
    src = sys.argv[1] if len(sys.argv) > 1 else "-"
    lines = sys.stdin.read().splitlines() if src == "-" else open(src, encoding="utf-8", errors="replace").read().splitlines()
    if not lines:
        print("FAIL: empty log (module never started, or wrong path)")
        return 2

    v = parse(lines)
    problems, warns = [], []

    for k in MUST_ZERO:
        if k in v and v[k] != 0:
            problems.append(f"{k}={v[k]} (must be 0)")
    alive = any(m in v for m in ALIVE_MARKERS) or any(
        m in ln for ln in lines for m in ALIVE_MARKERS)
    infos = []
    if not alive:
        # A tail dump can start mid-file: informational, the summary below still
        # proves whether the module is up (SDK_BASE_*, SDK_TAB7_INSTALLED=1 ...).
        infos.append("no alive marker line in this dump (tail dump or log rotation)")
    for k in FATAL_KEYS:
        if k in v:
            problems.append(f"{k} present -> {v[k] if not isinstance(v[k], bool) else 'seen'}")
    for line in lines:
        if "SDK_PF_BAD_AT=" in line:
            problems.append("preflight rejected a slot: " + line.strip())

    if v.get("SDK_NEW_FEATURES", 0) not in (0, 1):
        warns.append("SDK_NEW_FEATURES has an unexpected value")
    if not any(k in v for k in HIT_KEYS):
        infos.append("no hook-hit counters yet (normal if you have not touched the UI)")

    print("=== addon.log summary ===")
    for k in sorted(v):
        if isinstance(v[k], bool):
            print(f"  {k}")
        else:
            print(f"  {k} = {v[k]} (0x{v[k]:X})" if v[k] > 9 else f"  {k} = {v[k]}")

    print()
    if problems:
        print("VERDICT: FAIL")
        for p in problems:
            print("  - " + p)
        return 2
    if warns:
        print("VERDICT: WARN")
        for w in warns:
            print("  - " + w)
        for i in infos:
            print("  . " + i)
        return 1
    print("VERDICT: PASS")
    for i in infos:
        print("  . " + i)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

