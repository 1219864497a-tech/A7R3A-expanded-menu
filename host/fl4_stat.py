#!/usr/bin/env python3
"""One-shot FL4 STAT capture: select a look -> half-press -> verdict.

Answers one question on a real camera: are all four pipelines actually
writing, or are they only "installed"?

It drives the kernel module's write() control channel through a tiny static
helper (/tmp_bt/fl4ctl, built by host\\build_fl4ctl.cmd) because the module
only printk()s its STAT line when somebody write()s to fd 0x7E59.

Two STAT dialects are understood:
  old .ko (16,344 B)  gen=.. cat=.. hooks=h0,h1,h2,h3,h4 en=.. app=.. byp=..
  new .ko (16,544 B)  gen=.. cat=.. en=.. app=.. byp=..
                      calls=..,.. (coord,photoA,preview,grid,photoB) gen=h0,..
Only the new one carries per-site call counts; the old one still carries the
"last hit generation" per site, which is enough to tell whether a pipeline
ever ran after the look was selected.

Usage
  python host\\fl4_stat.py                  # interactive, look 3
  python host\\fl4_stat.py --sel 7          # pick look 7
  python host\\fl4_stat.py --wait 20        # no prompt, wait 20 s
  python host\\fl4_stat.py --diag           # dump raw camera evidence only
  python host\\fl4_stat.py --selftest       # offline parser/verdict check

  or just double-click 抓取四管线STAT.cmd at the repo root.

Exit codes: 0 all four pipelines proved, 1 something is missing, 2 setup issue.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent          # <repo>/host
LOCAL_HELPER = HERE / "fl4ctl"
DEFAULT_REPO = HERE.parent                      # <repo>
REMOTE = "/tmp_bt/fl4ctl"

RE_NEW = re.compile(
    r"gen=(\d+) sel=(\d+) mask=([0-9a-fA-F]+) str=(\d+) cat=(\d+) en=(\d{5}) "
    r"app=(\d+),(\d+) byp=(\d+),(\d+)")
RE_OLD = re.compile(
    r"gen=(\d+) sel=(\d+) mask=([0-9a-fA-F]+) str=(\d+) cat=(\d+) "
    r"hooks=(\d+),(\d+),(\d+),(\d+),(\d+) en=(\d{5}) "
    r"app=(\d+),(\d+) byp=(\d+),(\d+)")
RE_CALLS = re.compile(
    r"calls=(\d+),(\d+),(\d+),(\d+),(\d+)\s+\(coord,photoA,preview,grid,photoB\)\s+"
    r"gen=(\d+),(\d+),(\d+),(\d+),(\d+)")

SITE_NAMES = ("coord", "photoA", "preview", "grid", "photoB")


def say(msg: str = "") -> None:
    print(msg, flush=True)


class Sample:
    """One STAT snapshot parsed out of dmesg."""

    def __init__(self) -> None:
        self.gen = self.sel = self.mask = self.strength = self.cat = 0
        self.en = "00000"
        self.app = (0, 0)
        self.byp = (0, 0)
        self.hits = (0, 0, 0, 0, 0)
        self.calls: tuple | None = None
        self.dialect = "?"

    @classmethod
    def parse(cls, text: str) -> "Sample | None":
        s = cls()
        old = [m for m in RE_OLD.finditer(text)]
        new = [m for m in RE_NEW.finditer(text)]
        calls = [m for m in RE_CALLS.finditer(text)]

        if old:
            m = old[-1]
            s.dialect = "old"
            s.gen = int(m.group(1))
            s.sel = int(m.group(2))
            s.mask = int(m.group(3), 16)
            s.strength = int(m.group(4))
            s.cat = int(m.group(5))
            s.hits = tuple(int(m.group(i)) for i in range(6, 11))
            s.en = m.group(11)
            s.app = (int(m.group(12)), int(m.group(13)))
            s.byp = (int(m.group(14)), int(m.group(15)))
        elif new:
            m = new[-1]
            s.dialect = "new"
            s.gen = int(m.group(1))
            s.sel = int(m.group(2))
            s.mask = int(m.group(3), 16)
            s.strength = int(m.group(4))
            s.cat = int(m.group(5))
            s.en = m.group(6)
            s.app = (int(m.group(7)), int(m.group(8)))
            s.byp = (int(m.group(9)), int(m.group(10)))
        else:
            return None

        if calls and s.dialect == "new":
            c = calls[-1]
            s.calls = tuple(int(c.group(i)) for i in range(1, 6))
            s.hits = tuple(int(c.group(i)) for i in range(6, 11))
        return s

    def counts(self) -> str:
        if self.calls is None:
            return f"hooks={','.join(map(str, self.hits))}"
        return (f"calls={','.join(map(str, self.calls))} "
                f"hits={','.join(map(str, self.hits))}")

    def summary(self) -> str:
        return (f"[{self.dialect}] gen={self.gen} sel={self.sel} mask={self.mask:x} "
                f"cat={self.cat} en={self.en} app={self.app[0]},{self.app[1]} "
                f"byp={self.byp[0]},{self.byp[1]} {self.counts()}")


def delta(new: tuple, old: tuple) -> tuple:
    return tuple(n - o for n, o in zip(new, old))


def verdict(base: Sample, picked: Sample, after: Sample) -> int:
    say()
    say("=" * 62)
    say("结果")
    say("=" * 62)

    gen_sel = picked.gen
    dcalls = delta(after.calls, picked.calls) if after.calls else None
    dapp = delta(after.app, picked.app)
    dbyp = delta(after.byp, picked.byp)

    say(f"  站点安装     en={after.en}  ({sum(c == '1' for c in after.en)}/5 已写入)")
    say(f"  四路使能     mask={after.mask:#x}  "
        f"({'矩阵/系数/gamma/网格 = 全开' if after.mask & 0xF == 0xF else '未全开'})")
    say(f"  已选 look    sel={after.sel}   (gen {base.gen} -> {gen_sel} -> {after.gen})")
    say(f"  look 数量    cat={after.cat}")
    if dcalls is not None:
        say(f"  选中后增量   calls={','.join(map(str, dcalls))}  "
            f"app={dapp[0]},{dapp[1]}  byp={dbyp[0]},{dbyp[1]}")
    else:
        say(f"  选中后增量   app={dapp[0]},{dapp[1]}  byp={dbyp[0]},{dbyp[1]}"
            f"   （旧版 .ko 无 calls 计数，用命中代判断）")
    say(f"  命中代       {','.join(map(str, after.hits))}   "
        f"（各站最后一次运行时的 gen，当前 {after.gen}）")
    say()

    good: list[str] = []
    bad: list[str] = []

    def ran(i: int) -> bool:
        if dcalls is not None and dcalls[i] > 0:
            return True
        return gen_sel > 0 and after.hits[i] >= gen_sel

    if after.en != "11111":
        bad.append("站点没装全（en 不是 11111）")
    if after.mask & 0xF != 0xF:
        bad.append("mask 没开到 0xF，有管线被关掉")
    if after.sel == 0 or gen_sel == base.gen:
        bad.append("look 没选上（sel=0 或 gen 没变）")

    if ran(0):
        how = f"{dcalls[0]} 次调用" if dcalls is not None else f"命中代 {after.hits[0]}"
        good.append(f"矩阵+系数（coord）：{how}")
    else:
        bad.append("矩阵+系数（coord）：**一次都没进** —— 这一路没被调用，"
                   "不是探针/计数器的问题")

    if (dcalls is not None and dcalls[2] > 0) or dapp[0] > 0 or ran(2):
        good.append(f"gamma 预览：替换 {dapp[0]} 次"
                    + (f"，{dcalls[2]} 次调用" if dcalls is not None else ""))
    else:
        bad.append("gamma 预览：钩子没跑")

    dphoto = (dcalls[1] + dcalls[4]) if dcalls is not None else 0
    if dphoto > 0 or dapp[1] > 0 or ran(1) or ran(4):
        good.append(f"gamma 拍照：替换 {dapp[1]} 次"
                    + (f"，{dphoto} 次调用" if dcalls is not None else ""))
    else:
        # The photoA/photoB sites are the CAP-parameter copies; they only run
        # when a picture is actually taken.  A half-press alone proves nothing.
        bad.append("gamma 拍照：这次没测到 —— 那两处只在**实拍**时跑；"
                   "刚才若没拍，请实拍一张再跑")

    if ran(3):
        how = f"{dcalls[3]} 次调用" if dcalls is not None else f"命中代 {after.hits[3]}"
        good.append(f"3D 网格（grid）：{how}")
    else:
        bad.append("3D 网格（grid）：钩子没进")

    say("  通过：")
    for g in good:
        say(f"    ✓ {g}")
    if not good:
        say("    （无）")
    say("  未通过：")
    for b in bad:
        say(f"    ✗ {b}")
    if not bad:
        say("    无")

    say()
    if not bad:
        say("  => 四条管线确认同时在线：矩阵/系数 + gamma(预览) + gamma(拍照) + 3D 网格")
        return 0
    photo_only = all("拍照" in b for b in bad)
    if photo_only:
        say("  => 前三条（矩阵/系数、gamma 预览、3D 网格）已确认在线；")
        say("     拍照 gamma 还缺一次**实拍**：拍一张 JPEG 后重跑本脚本。")
        say("     实拍了仍然是 0，才说明拍照那两处钩子在本固件上真没跑。")
        return 1
    if any("矩阵+系数" in b for b in bad):
        say("  => 矩阵/系数大概率没生效。先排除「没触发参数重建」：")
        say("     改一次白平衡或照片风格，再半按一次快门，重跑本脚本。")
        say("  => 仍是 0 就是真没通，不是计数器坏了。")
    return 1


# --------------------------------------------------------------------------
# camera side
# --------------------------------------------------------------------------
def connect(repo: Path):
    sys.path[:0] = [str(repo / "host"), str(repo / "tools"),
                    str(repo / "host" / "vendor"), str(repo / ".toolchain")]
    import deploy_ram as D  # noqa: E402

    ctx = D.open_usb_drivers()
    driver = ctx.__enter__()
    # Read-only diagnostic: it is normally run while the camera already sits in
    # Service Mode (after an injection), where CameraInfo is not available.
    # It sends no injected code and no model-dependent offsets, so the online
    # model gate is deliberately not applied here.
    dev = D.ensure_service_terminal(driver, force=False, require_model=False)
    backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
    sh = lambda cmd, timeout=120: D.shell_command(dev, cmd, timeout=timeout)  # noqa: E731
    return D, ctx, backend, sh


def ensure_tmpbt(sh) -> None:
    m = sh("/bin/busybox grep ' /tmp_bt ' /proc/mounts").strip()
    if "tmpfs" not in m:
        sh("if [ ! -d /tmp_bt ]; then mkdir -p /tmp_bt; fi")
        sh("mount -t tmpfs -o size=16M none /tmp_bt")


def push_helper(D, backend, sh) -> None:
    want = LOCAL_HELPER.read_bytes()
    listing = sh(f"/bin/busybox ls -l {REMOTE} 2>/dev/null").strip()
    fresh = any(tok.isdigit() and int(tok) == len(want) for tok in listing.split())
    if fresh:
        say(f"[*] 相机上已有 {REMOTE}（{len(want)} B），跳过上传")
    else:
        sh(f"rm -f {REMOTE} 2>&1; echo RM_$?")
        say(f"[*] 上传 {LOCAL_HELPER.name} ({len(want)} B) -> {REMOTE}")
        D.upload_tmpbt(backend, sh, REMOTE, want)
    sh(f"/bin/busybox chmod 755 {REMOTE}; echo CHMOD_$?")
    smoke = sh(f"{REMOTE} 2>&1").strip()
    if "usage" not in smoke:
        raise SystemExit(f"[!] 相机上跑不起 {REMOTE}：{smoke[:200]}\n"
                         "    /tmp_bt 是 noexec、或文件没传完整，都会这样。")
    say("    fl4ctl 可执行 ✓")


def diag(sh) -> None:
    steps = [
        ("内核模块", "/bin/busybox lsmod 2>/dev/null | /bin/busybox grep a7r3 || "
                     "echo '(lsmod 里没有 a7r3*)'"),
        ("dmesg 命中数", "/bin/busybox dmesg | /bin/busybox grep -c a7r3_fl4 || true"),
        ("dmesg 尾部", "/bin/busybox dmesg | /bin/busybox tail -n 10"),
        ("fl4ctl stat", f"{REMOTE} stat 2>&1"),
        ("stat 之后的 dmesg 尾部", "/bin/busybox dmesg | /bin/busybox tail -n 6"),
    ]
    for name, cmd in steps:
        say(f"--- {name}")
        say(sh(cmd).rstrip())
        say()


def capture(sh, label: str) -> Sample:
    say(f"[*] STAT 抓取：{label}")
    out = sh(f"{REMOTE} stat 2>&1").strip()
    say(f"    {out}")
    if "rc=0" not in out:
        raise SystemExit("[!] STAT 写入失败（模块的 write 钩子没接住这个 fd）\n"
                         "    -9/-22 之外的值看 fl4ctl 输出；-9 = 模块没装")
    time.sleep(0.6)
    txt = sh("/bin/busybox dmesg | /bin/busybox grep a7r3_fl4 "
             "| /bin/busybox tail -n 10")
    sample = Sample.parse(txt)
    if sample is None:
        say()
        say("[!] fl4ctl 说写入成功，但 dmesg 里没有可识别的 STAT 行。原始证据：")
        say("---- dmesg grep a7r3_fl4 ----")
        say(txt.rstrip() or "(空)")
        say()
        diag(sh)
        raise SystemExit("[!] 上面的原始输出请原样贴回来。")
    say(f"    {sample.summary()}")
    return sample


def selftest() -> int:
    old_base = ("[   12.0] a7r3_fl4: gen=1 sel=0 mask=f str=10 cat=18 "
                "hooks=0,0,1,1,0 en=11111 app=0,0 byp=913,0")
    old_pick = ("[   14.0] a7r3_fl4: gen=2 sel=3 mask=f str=10 cat=18 "
                "hooks=0,0,2,1,0 en=11111 app=1,1 byp=915,0")
    old_good = ("a7r3_fl4: gen=2 sel=3 mask=f str=10 cat=18 "
                "hooks=2,2,2,2,2 en=11111 app=41,6 byp=916,0")
    old_dead = ("a7r3_fl4: gen=2 sel=3 mask=f str=10 cat=18 "
                "hooks=0,2,2,2,2 en=11111 app=41,6 byp=916,0")

    new_base = ("a7r3_fl4: gen=1 sel=0 mask=f str=10 cat=18 en=11111 "
                "app=0,0 byp=913,0\n"
                "a7r3_fl4: calls=2,1,913,1,1 (coord,photoA,preview,grid,photoB) "
                "gen=1,1,1,1,1")
    new_pick = ("a7r3_fl4: gen=2 sel=3 mask=f str=10 cat=18 en=11111 "
                "app=1,1 byp=915,0\n"
                "a7r3_fl4: calls=2,1,916,1,1 (coord,photoA,preview,grid,photoB) "
                "gen=1,1,2,1,1")
    new_good = ("a7r3_fl4: gen=2 sel=3 mask=f str=10 cat=18 en=11111 "
                "app=41,6 byp=916,0\n"
                "a7r3_fl4: calls=5,4,990,3,4 (coord,photoA,preview,grid,photoB) "
                "gen=2,2,2,2,2")

    rc = []
    for name, base, pick, after, want in [
        ("旧版 .ko：四条全通", old_base, old_pick, old_good, 0),
        ("旧版 .ko：coord 未进", old_base, old_pick, old_dead, 1),
        ("旧版 .ko：没实拍（拍照未测）", old_base, old_pick,
         ("a7r3_fl4: gen=2 sel=3 mask=f str=10 cat=18 "
          "hooks=2,0,2,2,0 en=11111 app=41,0 byp=916,0"), 1),
        ("新版 .ko：四条全通", new_base, new_pick, new_good, 0),
    ]:
        say(f"---- selftest: {name}")
        got = verdict(Sample.parse(base), Sample.parse(pick), Sample.parse(after))
        say(f"     rc={got} (want {want})")
        rc.append(got == want)
    say(f"\nselftest: {'PASS' if all(rc) else 'FAIL'}")
    return 0 if all(rc) else 3


def main() -> int:
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", type=Path,
                    default=Path(os.environ.get("A7R3A_REPO", str(DEFAULT_REPO))))
    ap.add_argument("--sel", type=int, default=3, help="look 序号（默认 3）")
    ap.add_argument("--mask", type=lambda s: int(s, 0), default=None,
                    help="顺手设置管线掩码，例如 0xf")
    ap.add_argument("--wait", type=int, default=0,
                    help="不按回车，等待 N 秒后抓取")
    ap.add_argument("--diag", action="store_true", help="只抓原始证据")
    ap.add_argument("--selftest", action="store_true", help="离线自检")
    a = ap.parse_args()

    if a.selftest:
        return selftest()

    if not LOCAL_HELPER.is_file():
        say("[!] 缺少 host\\fl4ctl —— 先跑 host\\build_fl4ctl.cmd")
        return 2
    if not a.repo.is_dir():
        say(f"[!] 仓库不存在：{a.repo}（用 --repo 指定）")
        return 2

    say("=" * 62)
    say(" FL4 四管线 STAT 抓取")
    say("=" * 62)

    ctx = sh = None
    log: list[str] = []
    try:
        D, ctx, backend, sh = connect(a.repo)
        ensure_tmpbt(sh)
        push_helper(D, backend, sh)

        if a.diag:
            diag(sh)
            return 0

        base = capture(sh, "安装后基线")
        log.append(base.summary())

        if base.cat == 0:
            say()
            say("[!] cat=0：相机端还没加载 look 目录。")
            say("    第 2 页进一次 LUT 页（从 SD 卡读 LUT\\ 或 ZVC\\），或重注 .so。")
            return 2

        if a.mask is not None:
            sh(f"{REMOTE} mask {a.mask}")
            time.sleep(0.3)

        say(f"[*] 选择 look {a.sel}")
        out = sh(f"{REMOTE} sel {a.sel}").strip()
        say(f"    {out}")
        if "rc=0" not in out:
            say("[!] SEL 被拒（-22 = 序号超过 cat，-16 = 正在加载）")
            return 2
        picked = capture(sh, "选中之后")
        log.append(picked.summary())

        if a.wait > 0:
            say(f"[*] 等待 {a.wait}s —— 现在半按快门 / 改一次白平衡")
            time.sleep(a.wait)
        else:
            say()
            say(">>> 现在请做两件事，然后按回车：")
            say("      1) 半按快门对焦一次（触发色彩参数重建）")
            say("      2) 再**实拍一张 JPEG**（触发拍照管线；对焦不拍不算）")
            try:
                input(">>> 完成后按回车继续 ...")
            except EOFError:
                pass

        after = capture(sh, "动作之后")
        log.append(after.summary())

        rc = verdict(base, picked, after)

        if base.sel != a.sel:
            say(f"[*] 还原到脚本运行前的选择：sel={base.sel}")
            sh(f"{REMOTE} sel {base.sel}")

        logfile = Path.cwd() / f"fl4_stat_{time.strftime('%Y%m%d-%H%M%S')}.txt"
        logfile.write_text("\n".join(log) + "\n", encoding="utf-8")
        say(f"\n[*] 已保存：{logfile}")
        return rc
    except SystemExit:
        raise
    except Exception as exc:  # noqa: BLE001
        say(f"[!] {type(exc).__name__}: {exc}")
        say("    相机没连上 / 正在睡眠 / 端口被占用，都可能这样。")
        return 2
    finally:
        try:
            if ctx is not None:
                ctx.__exit__(None, None, None)
        except Exception:
            pass


if __name__ == "__main__":
    raise SystemExit(main())
