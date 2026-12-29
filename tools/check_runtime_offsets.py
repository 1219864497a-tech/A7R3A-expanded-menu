#!/usr/bin/env python3
"""Audit literal V2 runtime-resolver calls against the verified A7R3A map.

The resolver itself is fail-closed (an unknown library/symbol returns zero),
but a missing entry would otherwise only show up on the camera as a disabled
feature.  Fail the branch build when a newly ported module asks for a tuple
that is not present in the pinned V2.10 ``rt_map.json``.

Only literal calls are checked.  This complements the source rebase report;
it does not turn an unchecked raw address into a verified one.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAP_PATH = ROOT / "tools" / "rt_map.json"

# V2's rebase_latest.py writes filename-based calls, while rt_map.json uses
# short library tags.  Keep this table identical to that helper's TAG_FILE.
TAG_FILE = {
    "libObj.so": "libObj.so",
    "vu2": "viewUnified2.so",
    "vu4": "viewUnified4.so",
    "vu7": "viewUnified7.so",
    "libmpr.so": "libmpr.so",
    "libBizFw.so": "libBizFw.so",
    "libInfraFsys.so": "libInfraFsys.so",
    "media": "libInfraMediaCommon.so",
    "cc": "CautionConfig.so",
    "bkp": "libbackup.so",
    "wlr": "libWlanResource.so",
    "ns": "libNetService.so",
    "nfc": "libInfraNfc.so",
    "osal": "libosal_uipc.so",
}

CALL_RE = re.compile(
    r'\ba7r3_rt_(func|got|plt)\s*\(\s*"([^"]+)"\s*,\s*"([^"]+)"\s*\)'
)


def approved_calls() -> set[tuple[str, str, str]]:
    rows = json.loads(MAP_PATH.read_text(encoding="utf-8"))
    approved: set[tuple[str, str, str]] = set()
    for key, row in rows.items():
        kind = row.get("kind")
        if kind == "got":
            api = "got"
            lib = row["lib"]
        elif kind == "sym" and row.get("from_plt"):
            api = "plt"
            lib = row["from_plt"]
        elif kind == "sym":
            api = "func"
            lib = row["lib"]
        else:
            raise ValueError(f"{key}: unsupported resolver kind {kind!r}")
        lib = TAG_FILE.get(lib, lib)
        approved.add((api, lib, row["sym"]))
    return approved


def audit_source(
    text: str,
    label: str,
    approved: set[tuple[str, str, str]],
) -> list[str]:
    problems: list[str] = []
    for match in CALL_RE.finditer(text):
        api, lib, sym = match.groups()
        if (api, lib, sym) not in approved:
            line = text.count("\n", 0, match.start()) + 1
            problems.append(
                f"{label}:{line}: unverified resolver tuple "
                f"a7r3_rt_{api}({lib!r}, {sym!r})"
            )
    return problems


def audit(tree: Path) -> list[str]:
    approved = approved_calls()
    problems: list[str] = []
    for path in sorted(list(tree.rglob("*.c")) + list(tree.rglob("*.h"))):
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError as exc:
            problems.append(f"{path}: unreadable: {exc}")
            continue
        problems.extend(audit_source(text, str(path), approved))
    return problems


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("tree", nargs="?", default=str(ROOT / "build" / "src"))
    args = parser.parse_args()
    tree = Path(args.tree)
    if not tree.is_dir():
        print(f"runtime-offset gate: source tree not found: {tree}", file=sys.stderr)
        return 2
    problems = audit(tree)
    if problems:
        print("runtime-offset gate: FAIL", file=sys.stderr)
        for problem in problems:
            print("  " + problem, file=sys.stderr)
        return 1
    print("runtime-offset gate: PASS (all literal resolver calls are in V2.10 rt_map)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
