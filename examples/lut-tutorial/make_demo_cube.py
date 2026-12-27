#!/usr/bin/env python3
"""Generate the small demo .cube used by docs/LUT-CONVERT-TUTORIAL.md.

The look is intentionally simple (slightly warm) so the tutorial can show the
whole .cube -> camera .bin path with a tiny, reproducible input.
"""
from __future__ import annotations

from pathlib import Path

SIZE = 17                    # small for the repo; real looks normally use 33
HERE = Path(__file__).resolve().parent
OUT = HERE / "tutorial-warm.cube"


def look(r: float, g: float, b: float) -> tuple[float, float, float]:
    r2 = r * 1.05 + 0.012
    g2 = g * 1.01 + 0.004
    b2 = b * 0.93
    return tuple(max(0.0, min(1.0, v)) for v in (r2, g2, b2))


def main() -> int:
    lines = ['TITLE "Tutorial Warm"', f"LUT_3D_SIZE {SIZE}",
             "DOMAIN_MIN 0 0 0", "DOMAIN_MAX 1 1 1"]
    for bi in range(SIZE):            # blue slowest
        for gi in range(SIZE):        # green
            for ri in range(SIZE):    # red fastest
                R, G, B = look(ri / (SIZE - 1), gi / (SIZE - 1), bi / (SIZE - 1))
                lines.append(f"{R:.6f} {G:.6f} {B:.6f}")
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"wrote {OUT} ({len(lines)} lines)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
