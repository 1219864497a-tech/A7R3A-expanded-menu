"""Summarise a /tmp_bt/addon.log dump and give a go/no-go verdict.

    python addon_log.py addon.log
    type log.txt | python addon_log.py -

Exit code: 0 = PASS, 1 = WARN, 2 = FAIL. Designed for the device test step
gates: run it after every injection, do not eyeball the log.
"""

from __future__ import annotations

import re
import sys

MUST_ZERO = ("SDK_PF_BAD", "SDK_TEARDOWN_REMAINDER", "SDK_QUIT_LIVE")
# any one of these proves the module's worker actually started
ALIVE_MARKERS = ("SDK_A7R3A_PORT_ALIVE", "SDK_R3A_ALL_ALIVE", "SDK_MIN_CTOR",
                 "SDK_MIN_ALIVE", "SDK_STEP1_CTOR", "SDK_STEP_DONE")
FATAL_KEYS = (
    "SDK_FAULT", "SDK_TAB7_INSTALL_ERR", "SDK_MASK_MISMATCH",
    "SDK_FB_FAIL", "SDK_MASK_NO_MOD",
)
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


def decode_log_bytes(raw: bytes) -> str:
    """Decode old PowerShell Tee-Object logs (UTF-16) and current UTF-8 logs."""
    if raw.startswith((b"\xff\xfe", b"\xfe\xff")):
        return raw.decode("utf-16", errors="replace")
    if raw.startswith(b"\xef\xbb\xbf"):
        return raw.decode("utf-8-sig", errors="replace")
    return raw.decode("utf-8", errors="replace")


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    src = args[0] if args else "-"
    if src == "-":
        lines = sys.stdin.read().splitlines()
    else:
        with open(src, "rb") as handle:
            lines = decode_log_bytes(handle.read()).splitlines()
    if not lines:
        print("FAIL: empty log (module never started, or wrong path)")
        return 2

    v = parse(lines)
    problems, warns = [], []

    for k in MUST_ZERO:
        if k in v and v[k] != 0:
            problems.append(f"{k}={v[k]} (must be 0)")
    for k in ("SDK_PF_BAD", "SDK_PREFLIGHT_BAD"):
        if k not in v:
            warns.append(f"{k} missing (cannot prove preflight ran)")
        elif v[k] != 0:
            problems.append(f"{k}={v[k]} (must be 0)")
    alive = any(m in v for m in ALIVE_MARKERS) or any(
        m in ln for ln in lines for m in ALIVE_MARKERS)
    infos = []
    if not alive:
        # An arbitrary non-empty file is not a successful injection.
        warns.append("no alive marker line (module start is not proven)")
    for k in FATAL_KEYS:
        if k in v:
            problems.append(f"{k} present -> {v[k] if not isinstance(v[k], bool) else 'seen'}")
    for line in lines:
        if "SDK_PF_BAD_AT=" in line:
            problems.append("preflight rejected a slot: " + line.strip())
        if "SDK_INIT_ABORT=" in line:
            problems.append("module aborted a partial install: " + line.strip())
    for k in TP_FAIL:
        if k in v:
            problems.append(f"{k} present (touch calibration probe failed)")
    for k in ("SDK_INIT_ABORTED", "SDK_ALREADY_LOADED", "SDK_PREFLIGHT_ABORT"):
        if k in v:
            problems.append(f"{k} present (installation was refused/incomplete)")

    # For the stock full configuration, the seventh-tab installation marker is
    # a concrete proof that hook installation reached its final step.  A
    # truncated/foreign log that merely contains "PORT_ALIVE" must not pass.
    if v.get("SDK_INSTALL_MASK") == 0x7f and v.get("SDK_TAB7_INSTALLED") != 1:
        problems.append("full install mask but SDK_TAB7_INSTALLED=1 is missing")
    if "SDK_INSTALL_MASK" not in v and "SDK_DRY_ONLY_OK" not in v:
        warns.append("SDK_INSTALL_MASK missing (installation stage not proven)")
    if "SDK_INSTALL_COMPLETE" not in v:
        warns.append("SDK_INSTALL_COMPLETE missing (installation is dry, partial or unfinished)")
    # Issue #4: a LUT SD probe must either finish (NEW_LUT_AFTER) or the
    # worker must never reach the main loop.  A truncated log that still has
    # INSTALL_COMPLETE is impossible, but a stuck install can show only one.
    if "SDK_NEW_LUT_BEFORE" in v and "SDK_NEW_LUT_AFTER" not in v:
        problems.append("SDK_NEW_LUT_AFTER missing (LUT install blocked before returning)")
    if "SDK_LUT_TRY" in v and "SDK_MT_EN" not in v:
        warns.append("SDK_LUT_TRY seen but SDK_MT_EN missing (LUT scan may have stalled the worker)")
    if "SDK_A7R3A_PORT_QUIT" in v or "SDK_QUIT_LIVE" in v:
        warns.append("module logged a clean quit; this is not a live installation")
    if "SDK_INSTALL_MASK" in v and v["SDK_INSTALL_MASK"] != 0x7f:
        warns.append(f"partial gate run (SDK_INSTALL_MASK={v['SDK_INSTALL_MASK']}), not the full default install")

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
