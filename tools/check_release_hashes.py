#!/usr/bin/env python3
"""Verify dist/SHA256SUMS.txt without requiring any extra packages."""

from __future__ import annotations

import hashlib
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "dist"


def main() -> int:
    sums = DIST / "SHA256SUMS.txt"
    failures = 0
    for raw in sums.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line:
            continue
        expected, name = line.split(None, 1)
        name = name.lstrip("*").strip()
        path = DIST / name
        actual = hashlib.sha256(path.read_bytes()).hexdigest() if path.is_file() else "<missing>"
        if actual.lower() != expected.lower():
            failures += 1
            print(f"FAIL {name}: expected {expected}, got {actual}")
        else:
            print(f"OK   {name}")
    if failures:
        return 1
    print("release hashes: ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
