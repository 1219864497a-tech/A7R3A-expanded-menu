"""列出 .so 的未定义符号（dlopen(RTLD_NOW) 会因它们失败）。

    python tools/undef_check.py build/v6_pbfocus.so [more...]
"""

import struct
import sys
from pathlib import Path


def sections(d: bytes):
    shoff = struct.unpack_from("<I", d, 32)[0]
    shent = struct.unpack_from("<H", d, 46)[0]
    shnum = struct.unpack_from("<H", d, 48)[0]
    shstr = struct.unpack_from("<H", d, 50)[0]
    secs = [struct.unpack_from("<10I", d, shoff + i * shent) for i in range(shnum)]
    st = secs[shstr]
    out = {}
    for s in secs:
        end = d.index(b"\0", st[4] + s[0])
        out[d[st[4] + s[0]:end].decode("latin1")] = s
    return secs, out


def undefined(path: Path) -> list[tuple[str, str]]:
    """返回 [(名字, 绑定)]；绑定 'WEAK' 的未定义符号不会让 dlopen 失败。"""
    d = path.read_bytes()
    secs, by = sections(d)
    tab = by.get(".dynsym")
    if not tab:
        return []
    strt = secs[tab[6]]
    out = []
    for i in range(tab[5] // 16):
        q = tab[4] + i * 16
        sn, _sv, _ss, si, _so, sh = struct.unpack_from("<IIIBBH", d, q)
        if sn == 0 or sh != 0:
            continue
        end = d.index(b"\0", strt[4] + sn)
        name = d[strt[4] + sn:end].decode("latin1")
        bind = si >> 4
        out.append((name, "WEAK" if bind == 2 else "GLOBAL"))
    return out


def main(argv: list[str]) -> int:
    bad = 0
    for arg in argv[1:]:
        p = Path(arg)
        if not p.is_file():
            print(f"{arg}: 不存在")
            bad += 1
            continue
        u = undefined(p)
        strong = [n for n, b in u if b != "WEAK" and n != "pthread_create"]
        weak = [n for n, b in u if b == "WEAK"]
        tag = "OK  " if not strong else "FAIL"
        if strong:
            bad += 1
        extra = ""
        if weak:
            extra = f"  (弱引用 {len(weak)}，可为空)"
        print(f"{tag} {p.name:<22} {p.stat().st_size:>9,} B  "
              f"强未定义 {len(strong)}: {', '.join(strong[:4]) or '(无)'}{extra}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
