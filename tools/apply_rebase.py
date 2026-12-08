"""Apply the verified A7R3A rebase table to a port source tree.

Every offset in the port lives in a `#define NAME 0x...` line, so the rebase is
purely textual and reviewable:

    python apply_rebase.py --src <port>/src --out <port>/src_rebased [--check]

Rules
  PASS / STRUCT_OK  value already correct      -> untouched
  FIX               value proven wrong         -> replaced, old value kept in a comment
  REJECT            slot binds another symbol  -> neutralised to 0 with a reason,
                                                 so the feature fails closed instead
                                                 of hijacking an unrelated call
"""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
TABLE = {r["k"]: r for r in json.loads((HERE / "offsets_r3a.json").read_text(encoding="utf-8"))}
DEFINE = re.compile(r"^(\s*#define\s+)([A-Z0-9_]+)(\s+)(0x[0-9A-Fa-f]+)(UL|u|)\b(.*)$")

# the port spells two keys differently from the upstream headers
ALIASES = {"A7R3_LIBOBJ_IOCTL_GOT": "LIBOBJ_IOCTL_GOT"}

# entries that have no resolvable target at all and must not be re-enabled:
# 0x003CDCB5 is inside a function body (not an entry point) and the GOT slot it
# was paired with belongs to ~WrapperSettingUtil. Both are poisoned together.
EXTRA_REJECT = {
    "VU2_GET_DISP_TYPE_REAL": "0x003CDCB5 is mid-function, not an entry point",
}


def rebase_line(line: str, changed: list):
    m = DEFINE.match(line)
    if not m:
        return line
    key = m.group(2)
    if key in EXTRA_REJECT and int(m.group(4), 16) != 0:
        new = (f"{m.group(1)}{key}{m.group(3)}0x00000000{m.group(5) or 'UL'}"
               f"  /* REJECTED: {EXTRA_REJECT[key]} */")
        changed.append((key, m.group(4), "0x00000000", "REJECT"))
        return new + "\n"
    row = TABLE.get(ALIASES.get(key, key))
    if not row or row["verdict"] in ("PASS", "STRUCT_OK"):
        return line
    if row["verdict"] == "FIX":
        new = f"{m.group(1)}{key}{m.group(3)}0x{row['resolved']:08X}{m.group(5) or 'UL'}" \
              f"  /* rebased: was 0x{int(m.group(4), 16):08X} */"
        changed.append((key, m.group(4), f"0x{row['resolved']:08X}", "FIX"))
        return new + "\n"
    if row["verdict"] == "REJECT":
        new = (f"{m.group(1)}{key}{m.group(3)}0x00000000{m.group(5) or 'UL'}"
               f"  /* REJECTED: {row['evidence']} - feature must stay disabled */")
        changed.append((key, m.group(4), "0x00000000", "REJECT"))
        return new + "\n"
    return line


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--out", default=None, help="omit with --check")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--audit", action="store_true",
                    help="list every #define that looks like a library offset but has no verified entry")
    a = ap.parse_args()

    if a.audit:
        known = set(TABLE) | set(ALIASES) | set(EXTRA_REJECT)
        skip = ("F32_", "MASK", "ID_", "_ID", "SIZE", "COUNT", "LEN", "MAGIC", "SANITY")
        unknown = {}
        for f in sorted(list(Path(a.src).rglob("*.c")) + list(Path(a.src).rglob("*.h"))):
            for ln, line in enumerate(f.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                m = DEFINE.match(line)
                if not m:
                    continue
                key, val = m.group(2), int(m.group(4), 16)
                if key in known or any(t in key for t in skip):
                    continue
                if val < 0x1000 or val > 0x08000000:
                    continue
                unknown.setdefault(f.name, []).append((ln, key, val))
        total = sum(len(v) for v in unknown.values())
        print(f"AUDIT: {total} unverified offset define(s) in {len(unknown)} file(s)")
        for fn, items in unknown.items():
            print(f"  {fn}")
            for ln, key, val in items:
                print(f"      L{ln:<5} {key:<28} 0x{val:08X}")
        return 0

    src = Path(a.src)
    total = []
    files = sorted(list(src.rglob("*.c")) + list(src.rglob("*.h")))
    for f in files:
        rel = f.relative_to(src)
        text = f.read_text(encoding="utf-8", errors="replace").splitlines(keepends=True)
        changed: list = []
        out = [rebase_line(ln, changed) for ln in text]
        if changed:
            total.append((rel, changed))
            if not a.check and a.out:
                dst = Path(a.out) / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_text("".join(out), encoding="utf-8")
        elif not a.check and a.out:
            dst = Path(a.out) / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_text("".join(text), encoding="utf-8")

    n = sum(len(c) for _f, c in total)
    print(f"{'CHECK' if a.check else 'APPLY'}: {n} define(s) in {len(total)} file(s)")
    for rel, changed in total:
        print(f"  {rel}")
        for key, old, new, kind in changed:
            print(f"      {kind:<6} {key:<30} {old} -> {new}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
