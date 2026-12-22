"""Carry an existing A7R3A port (P5) forward onto the latest upstream tree.

Upstream HEAD is still an A7R3 project: every `#define` holds a v3.10 address.
This script rewrites those defines for A7R3A using, in order:

  1. the verified rebase table (offsets_r3a.json)        -> tag VERIFIED
  2. the same key already adapted in the P5 port tree    -> tag CARRIED
  3. nothing                                             -> tag TODO (reported)

Usage:
    python merge_port.py --base <upstream>/src --port <p5>/src --out <tree>
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TABLE = {r["k"]: r for r in json.loads((HERE / "offsets_r3a.json").read_text(encoding="utf-8"))}
DEFINE = re.compile(r"^(\s*#define\s+)([A-Z0-9_]+)(\s+)(0x[0-9A-Fa-f]+)(UL|u|)\b(.*)$")

# constants that are not library offsets: key codes, fd numbers, masks, floats
NON_OFFSET_HINTS = ("F32_", "MASK", "BACKUP", "BEEP", "QID_", "RES_ID", "SONY_", "KEY_", "FD_", "FLAG")


def collect(root: Path):
    m = {}
    for f in list(root.rglob("*.c")) + list(root.rglob("*.h")):
        for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
            g = DEFINE.match(line)
            if g:
                m.setdefault(g.group(2), int(g.group(4), 16))
    return m


# Real Sony offsets can contain a hint token (InputService::SetKeyRepeat has
# "KEY_"), so a few explicit names bypass the generic hint list.
OFFSET_NAME_ALLOW = {"LIBOBJ_SET_KEY_REPEAT", "VU2_GOT_SET_KEY_REPEAT"}


def is_offset(key: str, val: int) -> bool:
    if key in OFFSET_NAME_ALLOW:
        return 0x10000 <= val <= 0x08000000
    if any(h in key for h in NON_OFFSET_HINTS):
        return False
    return 0x10000 <= val <= 0x08000000


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", required=True)
    ap.add_argument("--port", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()

    base, port, out = Path(a.base), Path(a.port), Path(a.out)
    p5 = collect(port)
    stats = {"VERIFIED": [], "CARRIED": [], "TODO": []}

    for f in sorted(list(base.rglob("*.c")) + list(base.rglob("*.h"))):
        rel = f.relative_to(base)
        lines = f.read_text(encoding="utf-8", errors="replace").splitlines(keepends=True)
        res = []
        for line in lines:
            g = DEFINE.match(line)
            if not g:
                res.append(line)
                continue
            key, val = g.group(2), int(g.group(4), 16)
            if not is_offset(key, val):
                res.append(line)
                continue
            row = TABLE.get(key)
            if row and row.get("resolved"):
                new = row["resolved"]
                tag = "VERIFIED"
            elif key in p5 and is_offset(key, p5[key]):
                new = p5[key]
                tag = "CARRIED"
            else:
                stats["TODO"].append((rel.as_posix(), key, val))
                body = line.rstrip("\n")
                res.append(body + "  /* TODO(rebase): still A7R3 v3.10 */\n")
                continue
            stats[tag].append((rel.as_posix(), key, val, new))
            res.append(f"{g.group(1)}{key}{g.group(3)}0x{new:08X}{g.group(5) or 'UL'}"
                       f"  /* {tag}: was 0x{val:08X} */\n")
        dst = out / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text("".join(res), encoding="utf-8")

    for tag in ("VERIFIED", "CARRIED", "TODO"):
        print(f"{tag}: {len(stats[tag])}")
    if stats["TODO"]:
        print("\nstill on A7R3 addresses (need a resolver pass):")
        for rel, key, val in stats["TODO"]:
            print(f"  {rel:<34} {key:<30} 0x{val:08X}")
    # The report is diagnostic only.  On locked-down Windows checkouts the
    # tools/ directory can be readable while new files there are denied;
    # the rebased source tree has already been written, so do not turn a
    # report write failure into a build failure.
    try:
        Path(HERE / "merge_report.json").write_text(json.dumps(stats, indent=2), encoding="utf-8")
    except OSError as exc:
        print(f"warning: merge report not written: {exc}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
