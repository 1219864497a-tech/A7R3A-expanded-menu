#!/usr/bin/env python3
"""A7R3A one-click persistence installer (high-risk /etc persistence).

Run via ``一键固化.cmd`` (self-elevating).  The flow is deliberately fixed to
the A7R3A fw1.00, a pinned loader, a pinned FL4, and the last real-device
confirmed plugin.  Advanced users can supply another plugin with --plugin;
its ELF shape is still checked by persist_sd_layout.write_slot validation.

Steps:
  1. verify local artifacts (final dynamic-scan ARMED loader pin)
  2. auto-detect/stage the SD card's A7R3EXT\\PERSIST slot (no camera USB needed)
  3. auto-bind the camera USB driver to libusb-win32
  4. inspect /etc: same target is a safe no-op; free/partial/older A7R3A
     loader at our reserved path goes through staged atomic rewrite
  5. before ANY camera-side write, mount a 16M RAM tmpfs and require a fresh
     full nflasha10 backup; never touch an unrelated ld.so.preload
  6. restore the native Windows camera driver

The normal files are /etc/A7R3PRE.SO and /etc/ld.so.preload.  During an
upgrade/repair a non-referenced temp (/etc/A7R3PRE.NEW, /etc/ld.so.preload.NEW)
and the previous loader (/etc/A7R3PRE.PREV) are also used for rollback.
Never writes nflashB0/B1, nflasha5, a partition table, /usr, or /setting.  The
SD staging writes only under A7R3EXT\\PERSIST and never handles STATE=TRYING
automatically.
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import os
import re
import subprocess
import sys
import time
from contextlib import contextmanager
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "persist"))
import persist_sd_layout as L  # noqa: E402

# 2026-12-29: default plugin is the current auto-loaded build (touch/mask fixes
# + trimmed 5-page menu).  The old label-enabled addon_lut_zh_label.so stays in
# the pack as a rollback variant; --plugin still lets an advanced user supply
# another build.
ONECLICK_PACK = ROOT / "prebuilt" / "oneclick-a7r3a-20261226"
PLUGIN_DEFAULT = ONECLICK_PACK / "addon_lut.so"
PLUGIN_SIZE = 2298164
PLUGIN_SHA256 = "ff9b864d08cffc099b4a3fb2b761ec7f95deba3c0dd896bc5906b29700315fc1"

FL4_DEFAULT = ONECLICK_PACK / "a7r3_fl4_r3a.ko"
FL4_SIZE = 34652
FL4_SHA256 = "a54701b4aeadfba4928a505a352e43718741ca1f2625ecaf10c5362d1de83978"

# China-menu-compatible auto-trigger rebuild: based on the final d6ed0491
# dynamic-drive-scan loader (cefbad7), with the CertificationLogo/EXEC wait
# replaced by a bounded cold-boot readiness poll.  A mainland-China A7R3A
# stock menu has no CertificationLogo item, so the earlier label-loader
# never fired there.  This variant keeps the same mmc/FAT scan, lock-poison
# fail-closed rule, STATE/FL4/dlopen boot path and retry timeout (300 s).
# The earlier EXEC/label loader stays in this directory for other regions.
LOADER = (ONECLICK_PACK /
          "a7r3_auto_preload_cn.so")
LOADER_SIZE = 225952
LOADER_SHA256 = "dd718a0eefb5e8feec99c1ee43ac68d7982fb24192fc09e1231988b4f9d50b14"
LOADER_MD5 = "1a2a70722635c77edf064b3deaf2a7b1"
PRELOAD_TEXT = "/etc/A7R3PRE.SO\n"

PERSIST_DIR = Path("A7R3EXT") / "PERSIST"


class Refuse(RuntimeError):
    """A user-facing stopped-without-writing condition."""


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_file(path: Path, size: int, sha256: str, what: str) -> None:
    if not path.is_file():
        raise Refuse(f"缺少{what}: {path}")
    actual_size = path.stat().st_size
    actual_sha = sha256_file(path)
    if actual_size != size or actual_sha.lower() != sha256.lower():
        raise Refuse(
            f"{what}校验不符，拒绝安装: {path}\n"
            f"  size={actual_size} (want {size})\n"
            f"  sha256={actual_sha}\n  want  ={sha256}"
        )


def verify_artifacts(plugin: Path, fl4: Path) -> tuple[bytes, bytes]:
    # Loader and default plugin/FL4 are fixed pins.  A custom --plugin is
    # allowed for advanced users but still checked as an ELF32 DSO by layout.
    verify_file(LOADER, LOADER_SIZE, LOADER_SHA256, "持久化 loader")
    verify_file(fl4, FL4_SIZE, FL4_SHA256, "FL4 内核模块")
    if plugin.resolve() == PLUGIN_DEFAULT.resolve():
        verify_file(plugin, PLUGIN_SIZE, PLUGIN_SHA256, "默认插件")
    elif not plugin.is_file():
        raise Refuse(f"缺少插件: {plugin}")
    pb = plugin.read_bytes()
    fb = fl4.read_bytes()
    if not (L.PLUGIN_MIN <= len(pb) <= L.PLUGIN_MAX and
            len(pb) >= 52 and pb[:4] == b"\x7fELF" and pb[4] == 1 and pb[5] == 1
            and pb[16] == 3 and pb[18] == 40):
        raise Refuse("插件不是 A7R3A 可用的 ELF32 ET_DYN ARM 文件")
    if not (L.FL4_MIN <= len(fb) <= L.FL4_MAX and
            L.FL4_VERMAGIC in fb):
        raise Refuse("FL4 不是 A7R3A ABI-3 内核模块")
    return pb, fb


def _same_payload(m: dict, plugin: bytes, fl4: bytes) -> bool:
    return (m.get("plugin_size") == len(plugin) and m.get("fl4_size") == len(fl4)
            and m.get("plugin_sha256") == hashlib.sha256(plugin).digest()
            and m.get("fl4_sha256") == hashlib.sha256(fl4).digest())


def classify_camera_state(dso_md5: str | None, preload_state: str,
                          target_md5: str) -> dict:
    """Classify read-only camera findings into a repeat-safe write plan.

    The reserved file names are ours.  A previous/older or damaged loader at
    /etc/A7R3PRE.SO is recoverable (full backup + .PREV, staged rename); the
    one condition we never auto-edit is a non-empty foreign /etc/ld.so.preload,
    because that file may also be preloading someone else's libraries.
    """
    if preload_state not in ("missing", "empty", "ours", "foreign"):
        raise ValueError("bad preload state")
    if preload_state == "foreign":
        return {"action": "refuse", "reason":
                "/etc/ld.so.preload 含有未知内容（可能装载了其他组件）。为防破坏，"
                "一键固化不会改这个文件；请先备份并人工检查。"}
    if dso_md5 is None:
        if preload_state == "ours":
            return {"action": "repair", "dso_md5": None,
                    "need_loader": True, "need_preload": False, "had_dso": False,
                    "reason": "ld.so.preload 已指向 A7R3PRE.SO，但主文件缺失；将补回 loader"}
        return {"action": "fresh", "dso_md5": None,
                "need_loader": True, "need_preload": True, "had_dso": False,
                "reason": "相机 /etc 尚无固化入口，将首次安装 loader"}
    dso_md5 = dso_md5.lower()
    if not re.fullmatch(r"[0-9a-f]{32}", dso_md5):
        raise ValueError("bad dso md5")
    need_loader = dso_md5 != target_md5.lower()
    need_preload = preload_state != "ours"
    if not need_loader and not need_preload:
        return {"action": "installed", "dso_md5": dso_md5,
                "need_loader": False, "need_preload": False, "had_dso": True,
                "reason": "相机 /etc 已是本安装包的 loader 与 ld.so.preload"}
    if need_loader:
        return {"action": "upgrade", "dso_md5": dso_md5,
                "need_loader": True, "need_preload": need_preload, "had_dso": True,
                "reason": "检测到已有 A7R3A loader 但版本/内容不同；将备份旧文件后原子更新"}
    return {"action": "repair", "dso_md5": dso_md5,
            "need_loader": False, "need_preload": True, "had_dso": True,
            "reason": "loader 已是目标版本，但 ld.so.preload 缺失/为空；将只修复 preload"}


def parse_df_available_kb(text: str, mountpoint: str = "/etc") -> int | None:
    """Best-effort parse of BusyBox df output for /etc.

    Accepts the usual 1K-block table (percent column present or absent),
    header/units differences and extra trailing mount columns.  Returns None
    when no row for the requested mountpoint can be identified.
    """
    for line in reversed(text.strip().splitlines()):
        parts = line.split()
        if mountpoint and mountpoint not in parts:
            continue
        # Same layout deploy_ram.py already parses on this camera:
        # Filesystem  1K-blocks  Used  Available  Use%  Mounted on
        # This deliberately does not require a literal '%' on the usage column.
        if len(parts) >= 5 and parts[3].isdigit():
            return int(parts[3])
        pct = next((i for i, p in enumerate(parts) if p.endswith("%")), None)
        if pct is not None and pct >= 1:
            try:
                return int(parts[pct - 1])
            except (ValueError, IndexError):
                pass
        # Old BusyBox builds differ in whether Use% carries a literal '%'.
        # Match the three block counts directly followed (optionally) by a
        # usage column and the mount point.
        m = re.search(
            r"(?:^|\s)(\d+)\s+(\d+)\s+(\d+)(?:\s+\d+%?)?\s+"
            + re.escape(mountpoint) + r"\s*$", line)
        if m:
            try:
                return int(m.group(3))
            except ValueError:
                pass
    return None


def camera_free_kb(sh) -> tuple[int | None, list[tuple[str, str]]]:
    """Try several BusyBox df invocations and return the first parsed /etc row."""
    attempts: list[tuple[str, str]] = []
    for cmd in ("/bin/busybox df -k /etc", "/bin/busybox df -k",
                "/bin/busybox df /etc", "/bin/busybox df"):
        try:
            out = sh(cmd)
        except Exception as exc:  # transport error: record for diagnostics
            attempts.append((cmd, f"<exception: {exc!r}>"))
            continue
        attempts.append((cmd, out))
        if "applet not found" in out:
            # This A7R3A BusyBox has no df applet; the other synonyms would
            # fail identically, so skip quickly.  Free space is enforced by
            # the verified .NEW copy below instead (old active files untouched).
            break
        avail = parse_df_available_kb(out, "/etc")
        if avail is not None:
            return avail, attempts
    return None, attempts


def free_space_allows(avail_kb: int | None, need_kb: int) -> bool:
    """df is advisory on this firmware; None means rely on verified writes."""
    return avail_kb is None or avail_kb >= need_kb


def assess_sd(persist_dir: Path, plugin: bytes, fl4: bytes) -> dict:
    """Classify the SD state without writing.  Returns a plan dictionary.

    Only fresh/clean cards and cards already holding this exact plugin+FL4 are
    accepted.  Existing different payloads, malformed STATE and sticky TRYING
    are deliberately refused: a novice one-click must not overwrite them.
    """
    pdir = Path(persist_dir)
    try:
        state = L.read_state(pdir)
    except (OSError, ValueError) as exc:
        return {"action": "refuse", "reason": f"STATE.BIN 无效: {exc}；不要格式化，先保留现场"}
    valid = L.valid_slots(pdir)
    disabled = (pdir / L.DISABLE_NAME).exists()
    if state is not None and state["state"] == "TRYING":
        return {"action": "refuse", "reason":
                "SD 处于 TRYING（上次启动未完成健康检查）。为防止循环崩溃，一键流程不会自动删 STATE.BIN。"}
    if state is not None and state["state"] == "OK":
        sid = state["slot_id"]
        m = valid.get(sid)
        if m is None:
            return {"action": "refuse", "reason": "STATE=OK 指向的槽不完整/校验失败；先保留现场"}
        if m["seq"] != state["seq"] or m["digest"] != state["manifest_digest"]:
            return {"action": "refuse", "reason": "STATE 与槽清单不一致；先保留现场"}
        selected = L.pick_clean_slot(pdir)
        # A previous run may have staged the other slot with a higher seq and
        # stopped before the cold boot that validates it.  Never pretend the
        # old STATE slot is current when the loader would actually pick the
        # pending slot next boot.
        if selected != sid:
            pm = valid.get(selected)
            if pm is not None and pm["seq"] > state["seq"]:
                if _same_payload(pm, plugin, fl4):
                    return {"action": "ready", "reason":
                            f"另一槽 {L.SLOT_NAMES[selected]} seq={pm['seq']} 已暂存本包内容，"
                            "等待下次冷启动验证；不重复改 SD", "clear_disable": disabled}
                return {"action": "refuse", "reason":
                        "另一槽有待验证的新版内容，与本次安装包不同；先拔 USB 冷启动让它完成/报错，"
                        "不要在一键流程里盲目覆盖。"}
        if _same_payload(m, plugin, fl4):
            return {"action": "ready", "reason":
                    f"SD 已有本包内容在槽 {state['slot']} seq={state['seq']}",
                    "clear_disable": disabled}
        # Safe A/B update: keep the STATE=OK active slot intact and stage the
        # new payload into the other slot with a strictly higher seq.  The
        # loader validates that new slot on the next boot before updating STATE.
        other = 1 - sid
        new_seq = max([m2["seq"] for m2 in valid.values()] + [state["seq"]]) + 1
        occupied = any((pdir / n).exists() for n in (
            L.PLUGIN_NAMES[other], L.FL4_NAMES[other], L.MANIFEST_NAMES[other]))
        return {"action": "update", "slot": L.SLOT_NAMES[other], "seq": new_seq,
                "force": occupied, "base_slot": state["slot"],
                "base_seq": state["seq"], "base_digest": m["digest"],
                "clear_disable": disabled,
                "reason": f"保留当前 OK 槽 {state['slot']}（回滚保险），把新包写入另一槽 "
                          f"{L.SLOT_NAMES[other]} seq={new_seq}，下次冷启动验证后生效"}
    if valid:
        sid = L.pick_clean_slot(pdir)
        m = valid[sid]
        if _same_payload(m, plugin, fl4):
            return {"action": "ready", "reason":
                    f"SD 槽 {L.SLOT_NAMES[sid]} seq={m['seq']} 已是本包内容（尚无 STATE）",
                    "clear_disable": disabled}
        return {"action": "refuse", "reason":
                "SD 上有有效旧槽但没有 STATE，且内容非本包；不自动覆盖，请保留现场"}
    # No valid manifest.  Only a blank PERSIST directory (possibly just a
    # DISABLE marker) is safe for the first install.
    slot_files = [n for n in (*L.MANIFEST_NAMES.values(), *L.PLUGIN_NAMES.values(),
                              *L.FL4_NAMES.values()) if (pdir / n).exists()]
    if slot_files:
        return {"action": "refuse", "reason":
                "SD 的 PERSIST 已有不完整/无效槽文件，拒绝覆盖: " + ", ".join(slot_files)}
    return {"action": "fresh", "slot": "A", "seq": 1,
            "reason": "SD 是空的新布局，将写槽 A seq=1", "clear_disable": disabled}


def apply_sd_plan(persist_dir: Path, plan: dict, plugin: bytes, fl4: bytes) -> None:
    pdir = Path(persist_dir)
    action = plan.get("action")
    if action == "refuse":
        raise Refuse(plan.get("reason", "SD state refused"))
    if plan.get("clear_disable"):
        L.clear_disable(pdir)
        print("[*] 已清除 SD DISABLE 标记（之前被手动禁用）")
    before_state = None
    if action == "update":
        before_state = (pdir / L.STATE_NAME).read_bytes()
    if action == "fresh":
        # write_slot is payload-first, manifest-last and refuses occupied
        # slots / non-increasing seq.  It creates A7R3EXT\PERSIST as needed.
        mf = L.write_slot(pdir, plan["slot"], int(plan["seq"]), plugin, fl4)
        m = L.decode_manifest(mf)
        print(f"[OK] SD 已写入槽 {m['slot']} seq={m['seq']} manifest={m['digest'].hex()[:16]}")
    elif action == "update":
        # write_slot writes payloads first and the manifest last (= commit
        # marker).  We only ever target the non-active slot; the STATE=OK slot
        # stays untouched as the fallback.
        mf = L.write_slot(pdir, plan["slot"], int(plan["seq"]), plugin, fl4,
                          force=bool(plan.get("force")))
        m = L.decode_manifest(mf)
        after_state = (pdir / L.STATE_NAME).read_bytes()
        if after_state != before_state:
            raise Refuse("SD 更新过程中 STATE.BIN 发生变化；停止并保留现场")
        still_active = L.valid_slots(pdir).get(L.SLOT_IDS[plan["base_slot"]])
        if (still_active is None or still_active["seq"] != plan["base_seq"] or
                still_active["digest"] != plan["base_digest"]):
            raise Refuse("SD 更新后原 OK 槽/STATE 回滚保险不再一致；停止并保留现场")
        print(f"[OK] SD 已写入非当前槽 {m['slot']} seq={m['seq']} "
              f"manifest={m['digest'].hex()[:16]}；原槽 {plan['base_slot']} 未改动，"
              "下次冷启动会验证新槽")
    elif action == "ready":
        print("[OK] SD 已是本安装包内容，无需重复写入")
    else:
        raise Refuse(f"unknown SD plan: {action}")
    check = L.valid_slots(pdir)
    if not check:
        raise Refuse("SD 写后校验失败：没有有效槽")
    if not any(_same_payload(m, plugin, fl4) for m in check.values()):
        raise Refuse("SD 写后校验失败：槽内容与安装包不一致")


def preferred_sd_candidate(candidates: list[tuple[Path, bool]]) -> tuple[Path | None, bool]:
    """Pick the SD root without prompting when one is unambiguous.

    A camera in native USB Mass Storage mode can expose its SD card together
    with other removable volumes (PMHOME, empty slots, card readers, ...).
    ``A7R3EXT\\PERSIST`` is the stable marker: prefer the sole candidate that
    already has the persistent layout.  A lone blank candidate is still used
    for first-time setup.  More than one plausible root returns None so the
    caller asks instead of guessing.
    """
    with_layout = [root for root, has_layout in candidates if has_layout]
    if len(with_layout) == 1:
        return with_layout[0], True
    if len(candidates) == 1:
        return candidates[0][0], False
    return None, False


def select_sd(explicit: str | None) -> Path:
    if explicit:
        p = Path(explicit).expanduser()
        if len(str(p)) == 2 and str(p)[1] == ":":
            p = Path(str(p) + "\\")
        if not p.is_dir():
            raise Refuse(f"SD 路径不存在: {p}")
        return p
    if os.name != "nt":
        raise Refuse("自动找 SD 仅支持 Windows；请用 --sd 指定 SD 根目录")
    candidates: list[tuple[Path, bool]] = []
    k32 = ctypes.windll.kernel32
    for code in range(ord("D"), ord("Z") + 1):
        root = Path(f"{chr(code)}:\\")
        try:
            if not root.exists() or k32.GetDriveTypeW(str(root)) != 2:
                continue
        except OSError:
            continue
        candidates.append((root, (root / PERSIST_DIR).is_dir()))
    if not candidates:
        raise Refuse(
            "没有检测到可移动磁盘。请把 SD 卡插入电脑读卡器，或让相机以原生"
            "大容量存储模式连接（Windows 需能分配盘符），再运行；也可用 --sd E:\\ 指定。")
    preferred, by_layout = preferred_sd_candidate(candidates)
    if preferred is not None:
        if by_layout:
            print(f"[*] 自动选择含 {PERSIST_DIR} 的 SD: {preferred}")
        return preferred
    print("检测到多个可移动磁盘：")
    for i, (root, has_layout) in enumerate(candidates, 1):
        layout_tag = "(已有 A7R3EXT\\PERSIST)" if has_layout else ""
        print(f"  {i}. {root}  {layout_tag}")
    ans = input("请输入 SD 卡对应的序号: ").strip()
    if not ans.isdigit() or not (1 <= int(ans) <= len(candidates)):
        raise Refuse("无效选择")
    return candidates[int(ans) - 1][0]


def ask_token(prompt: str, token: str) -> None:
    print(prompt)
    ans = input(f"请输入大写 {token} 继续: ").strip()
    if ans != token:
        raise Refuse("用户取消，未做更改")


def _run(cmd: list[str], what: str) -> None:
    print(f"[*] {what}: {' '.join(str(x) for x in cmd)}")
    rc = subprocess.run(cmd, cwd=str(ROOT)).returncode
    if rc != 0:
        raise Refuse(f"{what} 失败 (exit={rc})")


def next_backup_dir() -> Path:
    """Return a new, unused build/oneclick-backup-<timestamp>[-N] path."""
    stamp = time.strftime("%Y%m%d-%H%M%S")
    base = ROOT / "build" / ("oneclick-backup-" + stamp)
    path, n = base, 1
    while path.exists():
        path = ROOT / "build" / ("oneclick-backup-" + stamp + f"-{n}")
        n += 1
    return path


def _restore_driver_or_fail(python: str) -> int:
    print("[*] 还原 Windows 相机驱动...")
    return subprocess.run(
        [python, "-u", str(ROOT / "host" / "win_usb_driver.py"), "restore"],
        cwd=str(ROOT)).returncode


def _is_admin() -> bool:
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


# --- camera-side helpers (called only by the Windows full flow) -------------
@contextmanager
def _camera_sh():
    sys.path.insert(0, str(ROOT / "host"))
    import deploy_ram as D  # noqa: PLC0415
    import r3a_inject as R  # noqa: PLC0415
    with D.open_usb_drivers() as driver:
        dev = R._open_terminal(D, driver, False, R._senser_wait_callback(), require_model=False)
        sh = lambda c, timeout=60: D.shell_command(dev, c, timeout=timeout)  # noqa: E731
        yield D, dev, sh


_CAM_MISSING = "__A7R3_MISSING__"
_CAM_NOTREG = "__A7R3_NOTREG__"


def _inspect_camera_with_sh(sh) -> dict:
    dso_raw = sh(
        "if [ -e /etc/A7R3PRE.SO ]; then "
        "if [ -f /etc/A7R3PRE.SO ]; then /bin/busybox md5sum /etc/A7R3PRE.SO; "
        f"else echo {_CAM_NOTREG}; fi; else echo {_CAM_MISSING}; fi").strip()
    pre_raw = sh(
        "if [ -e /etc/ld.so.preload ]; then "
        "if [ -f /etc/ld.so.preload ]; then /bin/busybox cat /etc/ld.so.preload; "
        f"else echo {_CAM_NOTREG}; fi; else echo {_CAM_MISSING}; fi")
    if dso_raw == _CAM_NOTREG:
        return {"action": "refuse", "reason": "/etc/A7R3PRE.SO 不是普通文件；不改动"}
    dso_md5 = None
    if dso_raw != _CAM_MISSING:
        m = re.search(r"(?im)^\s*([0-9a-f]{32})\b", dso_raw)
        if not m:
            return {"action": "refuse", "reason": "/etc/A7R3PRE.SO 的 md5 无法解析；不改动"}
        dso_md5 = m.group(1).lower()
    pre_stripped = pre_raw.strip()
    if pre_stripped == _CAM_NOTREG:
        return {"action": "refuse", "reason": "/etc/ld.so.preload 不是普通文件；不改动"}
    if pre_stripped == _CAM_MISSING:
        pre_state = "missing"
    elif pre_stripped == "":
        pre_state = "empty"
    elif pre_stripped == PRELOAD_TEXT.strip():
        pre_state = "ours"
    else:
        pre_state = "foreign"
    plan = classify_camera_state(dso_md5, pre_state, LOADER_MD5)
    plan.update({"preload_state": pre_state,
                 "preload_preview": (pre_stripped[:160] if pre_state == "foreign" else "")})
    return plan


def inspect_camera_etc() -> dict:
    """Read-only camera-side classification for repeat-safe installation."""
    with _camera_sh() as (_D, _dev, sh):
        return _inspect_camera_with_sh(sh)


def read_camera_etc() -> str:
    """Compatibility summary: installed / free / repair / upgrade / unknown."""
    plan = inspect_camera_etc()
    if plan["action"] == "installed":
        return "installed"
    if plan["action"] == "fresh":
        return "free"
    return plan["action"]


def prepare_ram_tmpfs() -> None:
    """Ensure /tmp_bt is a RAM tmpfs (needed for backup/install staging)."""
    with _camera_sh() as (_D, _dev, sh):
        kind = sh("if [ -d /tmp_bt ]; then echo DIR; elif [ -e /tmp_bt ]; then echo OTHER; else echo MISSING; fi").strip()
        if kind == "OTHER":
            raise Refuse("/tmp_bt 已存在但不是目录；拒绝挂载覆盖")
        if kind == "MISSING":
            # One tiny empty directory may be created on nflasha10 if this
            # pristine camera never had the RAM staging mount point.  The
            # loader's ensure_tmp_bt also only mounts a pre-existing directory.
            out_mk = sh("/bin/busybox mkdir /tmp_bt; echo RC_$?")
            if "RC_0" not in out_mk:
                raise Refuse("无法创建 /tmp_bt 目录；停止（未写 /etc）")
            print("[*] 相机原来没有 /tmp_bt，已创建一个空目录作 RAM 临时盘挂载点")
        out = sh("(/bin/busybox grep ' /tmp_bt ' /proc/mounts || /bin/busybox mount -t tmpfs -o size=16M tmpfs /tmp_bt); /bin/busybox grep ' /tmp_bt ' /proc/mounts")
        ok = any(len(parts) >= 3 and parts[1] == "/tmp_bt" and parts[2] == "tmpfs"
                 for parts in (line.split() for line in out.strip().splitlines()))
        if not ok:
            raise Refuse("无法把 /tmp_bt 确认为 16M tmpfs，停止（未写 /etc）")
        print("[OK] /tmp_bt 已是 RAM tmpfs")


def preflight_camera_free_space() -> int | None:
    """Read-only df probe BEFORE the long backup; fail fast with diagnostics."""
    with _camera_sh() as (_D, _dev, sh):
        avail, attempts = camera_free_kb(sh)
    if avail is None:
        if any("applet not found" in out for _cmd, out in attempts):
            print("[*] 相机的 BusyBox 未编入 df applet（applet not found）；跳过剩余空间预检。"
                  "写盘前会靠 .NEW 临时文件复制+MD5 校验保护活动文件，容量不足时会在改名旧文件前失败。")
            return None
        try:
            (ROOT / "build").mkdir(parents=True, exist_ok=True)
            diag = ROOT / "build" / "oneclick-last-df.txt"
            diag.write_text("\n\n".join(
                f"=== {cmd} ===\n{out}" for cmd, out in attempts),
                encoding="utf-8", errors="replace")
            print(f"[!] df 原始输出已保存: {diag}")
        except OSError as exc:
            print(f"[!] 无法保存 df 诊断: {exc!r}")
        for cmd, out in attempts:
            print(f"  {cmd}: {out[:800]!r}")
        print("[!] df 不可用/输出未知，但不阻断流程；实际写入仍由临时文件校验保护。")
        return None
    print(f"[OK] /etc 剩余空间约 {avail} KB（写前预检）")
    return avail


def write_camera_loader(data: bytes, expected: dict | None = None) -> bool:
    """Repeat-safe transactional update of the two boot-entry files.

    Order:
      - verify mount / target state / free space first
      - upload the new loader into /tmp_bt and verify MD5
      - save the current DSO (if any) as /etc/A7R3PRE.PREV, verified
      - copy into /etc/A7R3PRE.NEW, verify, then rename over the DSO
      - only if needed, write /etc/ld.so.preload.NEW, verify, then rename
      - verify the final two-file state; on DSO verification failure try
        to restore the previous DSO

    Nothing is written before a full nflasha10 backup has succeeded (the
    caller does that).  Returns False when an already-current installation is
    found and no camera write was needed.
    """
    if len(data) != LOADER_SIZE or hashlib.sha256(data).hexdigest().lower() != LOADER_SHA256:
        raise Refuse("持久化 loader 本地 pin 不匹配")
    md5 = hashlib.md5(data).hexdigest()
    tmp = "/tmp_bt/A7R3PRE.UP"
    dst = "/etc/A7R3PRE.SO"
    new = "/etc/A7R3PRE.NEW"
    prev = "/etc/A7R3PRE.PREV"
    pre = "/etc/ld.so.preload"
    pre_new = "/etc/ld.so.preload.NEW"
    with _camera_sh() as (D, dev, sh):
        def rc_of(out: str):
            for line in reversed(out.strip().splitlines()):
                if line.startswith("RC_"):
                    try:
                        return int(line[3:].strip())
                    except ValueError:
                        return None
            return None

        def fs_md5(path: str):
            raw = sh(f"/bin/busybox md5sum {path} 2>/dev/null").strip()
            m = re.match(r"(?i)^([0-9a-f]{32})\s", raw)
            return m.group(1).lower() if m else None

        def run_rc(command: str) -> int | None:
            return rc_of(sh(command + "; echo RC_$?"))

        mounts = sh("/bin/busybox cat /proc/mounts").strip().splitlines()
        etc_entry = None
        for line in mounts:
            p = line.split()
            if len(p) >= 4 and p[1] == "/etc":
                etc_entry = p
        if not etc_entry:
            raise Refuse("找不到 /etc 挂载，拒绝写入")
        if (etc_entry[0] != "/dev/nflasha10" or etc_entry[2] != "vfat" or
                "rw" not in etc_entry[3].split(",")):
            raise Refuse("/etc 不是可写的 /dev/nflasha10 vfat，拒绝写入: " + " ".join(etc_entry[:4]))
        tmps = [line.split() for line in mounts
                if len(line.split()) >= 4 and line.split()[1] == "/tmp_bt"]
        if not tmps or tmps[-1][2] != "tmpfs" or "rw" not in tmps[-1][3].split(","):
            raise Refuse("/tmp_bt 不是可写的 RAM tmpfs，拒绝写入")

        plan = _inspect_camera_with_sh(sh)
        if plan["action"] == "refuse":
            raise Refuse(plan["reason"])
        if plan["action"] == "installed":
            print("[OK] 写前复核：相机 /etc 已是目标版本，无需写入")
            return False
        if expected is not None:
            for key in ("action", "dso_md5", "preload_state"):
                if plan.get(key) != expected.get(key):
                    raise Refuse("备份后相机 /etc 状态发生变化，已停止；请重新运行检查。")
        need_loader = bool(plan["need_loader"])
        need_preload = bool(plan["need_preload"])
        had_dso = bool(plan["had_dso"])
        old_dso_md5 = plan.get("dso_md5")
        # Peak extra space: new RAM staging (not on /etc), /etc/A7R3PRE.NEW,
        # and /etc/A7R3PRE.PREV when replacing a previous loader.
        copies = (1 if need_loader else 0) + (1 if (need_loader and had_dso) else 0)
        need_kb = (copies * LOADER_SIZE + 64 * 1024 + 1023) // 1024
        avail, df_attempts = camera_free_kb(sh)
        if avail is None:
            if any("applet not found" in out for _cmd, out in df_attempts):
                print("[*] 相机 BusyBox 没有 df applet；跳过数值阈值。空间不足会在写 "
                      "/etc/A7R3PRE.NEW 或 .PREV 时失败，活动文件保持原样。")
            else:
                for cmd, out in df_attempts:
                    print(f"  {cmd}: {out[:800]!r}")
                print("[!] df 输出不可用，跳过数值阈值；由临时文件写入+MD5 校验保护活动文件。")
        if not free_space_allows(avail, need_kb):
            raise Refuse(f"/etc 剩余空间不足：{avail} KB < 需要 {need_kb} KB，拒绝写入")
        if avail is None:
            print("[OK] 写前检查：/etc=nflasha10 vfat rw，/tmp_bt=tmpfs rw；df 不可用，"
                  "改为写入时校验 / 失败不改活动文件")
        else:
            print(f"[OK] 写前检查：/etc=nflasha10 vfat rw，/tmp_bt=tmpfs rw，剩余 {avail} KB")

        uploaded = False
        try:
            if need_loader:
                backend = D.SenserPlatformBackend(D.SonySenserCamera(dev))
                sh(f"/bin/busybox rm -f {tmp}")
                uploaded = True
                D.upload_tmpbt(backend, sh, tmp, data, executable=False)
                if fs_md5(tmp) != md5:
                    raise Refuse("RAM 上传后 loader md5 不匹配，未写 /etc")

            # Keep the previous loader as an explicit rollback copy.  Stage it
            # first and only then rename so an interrupted copy cannot destroy
            # the older PREV.  This happens before touching the active DSO.
            if need_loader and had_dso:
                prev_new = prev + ".NEW"
                run_rc(f"/bin/busybox rm -f {prev_new}")
                if run_rc(f"/bin/busybox cp {dst} {prev_new}") != 0:
                    raise Refuse("保存旧 loader 备份失败，未改动 /etc/A7R3PRE.SO")
                if fs_md5(prev_new) != old_dso_md5:
                    sh(f"/bin/busybox rm -f {prev_new}")
                    raise Refuse("旧 loader 备份校验失败，未改动 /etc/A7R3PRE.SO")
                if run_rc(f"/bin/busybox mv -f {prev_new} {prev}") != 0 or fs_md5(prev) != old_dso_md5:
                    sh(f"/bin/busybox rm -f {prev_new}")
                    raise Refuse("旧 loader 备份落盘失败，未改动 /etc/A7R3PRE.SO")
                sh("/bin/busybox sync")
                print("[OK] 旧 loader 已保存为 /etc/A7R3PRE.PREV（可用于回滚）")

            if need_loader:
                # Remove only our own unreferenced temp names (left over from
                # a previous interrupted run).  The active files are untouched.
                sh(f"/bin/busybox rm -f {new}")
                if run_rc(f"/bin/busybox cp {tmp} {new}") != 0:
                    raise Refuse("写 /etc/A7R3PRE.NEW 失败；活动文件未改动")
                if fs_md5(new) != md5:
                    sh(f"/bin/busybox rm -f {new}")
                    raise Refuse("新 loader 的 /etc 临时文件校验失败；活动文件未改动")
                sh("/bin/busybox sync")
                mvrc = run_rc(f"/bin/busybox mv -f {new} {dst}")
                sh("/bin/busybox sync")
                got_dso = fs_md5(dst)
                if mvrc != 0 or got_dso != md5:
                    # Best-effort recovery: restore the verified old DSO.
                    if had_dso:
                        # If old dst is still intact, nothing more is needed.
                        if fs_md5(dst) != old_dso_md5:
                            sh(f"/bin/busybox rm -f {new}")
                            run_rc(f"/bin/busybox cp {prev} {new}")
                            run_rc(f"/bin/busybox mv -f {new} {dst}")
                            sh("/bin/busybox sync")
                        if fs_md5(dst) == old_dso_md5:
                            raise Refuse("新 loader 替换失败，已恢复并使用旧 loader；未继续改 preload")
                        raise Refuse("新 loader 替换失败且旧 loader 恢复未确认；请停止，使用完整备份/服务模式恢复")
                    # Fresh install: removing the unverified file returns to
                    # the original free state (preload was missing/empty).
                    if fs_md5(dst) != md5:
                        sh(f"/bin/busybox rm -f {dst}")
                    raise Refuse("新 loader 替换校验失败，已移除未验证的文件；preload 未写入")
                print("[OK] /etc/A7R3PRE.SO 已通过 .NEW 改名替换并读回校验")

            if need_preload:
                sh(f"/bin/busybox rm -f {pre_new}")
                if run_rc(f"echo {PRELOAD_TEXT.strip()} > {pre_new}") != 0:
                    sh(f"/bin/busybox rm -f {pre_new}")
                    raise Refuse("写 /etc/ld.so.preload.NEW 失败；原 preload 未改动")
                got_new_pre = sh(f"/bin/busybox cat {pre_new}").strip()
                if got_new_pre != PRELOAD_TEXT.strip():
                    sh(f"/bin/busybox rm -f {pre_new}")
                    raise Refuse("preload 临时文件校验失败；原 preload 未改动")
                sh("/bin/busybox sync")
                if run_rc(f"/bin/busybox mv -f {pre_new} {pre}") != 0:
                    sh(f"/bin/busybox rm -f {pre_new}")
                    raise Refuse("启用 ld.so.preload 的改名失败；loader 已写入但尚未启用，可重新运行修复")
                sh("/bin/busybox sync")
                if sh(f"/bin/busybox cat {pre}").strip() != PRELOAD_TEXT.strip():
                    raise Refuse("ld.so.preload 读回不一致；请勿重启，先保留现场")
                print("[OK] /etc/ld.so.preload 已通过临时文件改名启用并读回校验")

            final_plan = _inspect_camera_with_sh(sh)
            if final_plan["action"] != "installed":
                raise Refuse("写后最终状态不是 installed，请停止并保留现场: " + final_plan.get("reason", ""))
            return True
        finally:
            if uploaded:
                try:
                    sh(f"/bin/busybox rm -f {tmp}")
                except Exception:
                    pass


def check_camera_driver_flow(args, plugin: Path, fl4: Path) -> int:
    if os.name != "nt":
        raise Refuse("相机固化仅支持 Windows")
    if not _is_admin():
        raise Refuse("需要管理员权限：请通过 一键固化.cmd 启动（会自动弹 UAC）")
    python = sys.executable
    touched = False
    restore_rc = 0
    result = 1
    try:
        touched = True
        try:
            _run([python, "-u", str(ROOT / "host" / "win_usb_driver.py"), "auto-bind"],
                 "自动绑定/确认相机 USB 驱动")
        except Refuse as exc:
            raise Refuse(
                f"{exc}\n\n恢复提示：如果上面显示相机停在 Service Mode (0x0336) 且"
                "无驱动/libusb 绑定失败，这是上一次失败后还原驱动的残留状态。请拔掉 USB，"
                "把相机关机并拔电池等 10 秒再装回，开机回到正常大容量存储模式（设备应为 "
                "0x054C:0x0D99），然后重新双击 一键固化.cmd。不要在 0336 无驱动状态反复重试。")
        plan = inspect_camera_etc()
        print(f"[*] 相机 /etc 判定: {plan['action']} — {plan['reason']}")
        if plan["action"] == "refuse":
            raise Refuse(plan["reason"])
        if plan["action"] == "installed":
            print("[OK] 已是当前版本（可重复运行）；无需写 nflasha10")
            result = 0
        else:
            print(f"[*] 将要执行：{plan['action']}（会先完整备份，再原子更新，保留旧 loader 备份）")
            prepare_ram_tmpfs()
            preflight_camera_free_space()
            backup_dir = next_backup_dir()
            print("[*] 先做只读全量备份 /dev/nflasha10（10–60 分钟，请保持 USB 连接、不要断电）")
            _run([python, "-u", str(ROOT / "tools" / "nf10_backup_a7r3a.py"),
                  "--backup", str(backup_dir), "--confirm-a7r3a"], "只读备份 nflasha10")
            if not args.yes:
                print(f"[OK] 备份完成: {backup_dir}")
                ask_token(
                    "即将原子写入 /etc/A7R3PRE.SO（如为升级会有 /etc/A7R3PRE.PREV 旧版备份，"
                    "临时文件改名前会校验），并按需更新 /etc/ld.so.preload。", "YES")
            changed = write_camera_loader(LOADER.read_bytes(), expected=plan)
            after = inspect_camera_etc()
            if after["action"] != "installed":
                raise Refuse("写入后复读 /etc 校验未通过；请保留现场并参考 docs/ONE-CLICK-PERSIST.md")
            if changed:
                print("[OK] 相机 /etc 固化加载器已安装/更新并回读校验通过")
            result = 0
    finally:
        if touched:
            print("[*] 还原 Windows 相机驱动...")
            restore_rc = subprocess.run([python, "-u", str(ROOT / "host" / "win_usb_driver.py"),
                                         "restore"], cwd=str(ROOT)).returncode
            if restore_rc != 0:
                print("[!] 驱动还原未完成。请右键以管理员身份运行：")
                print(f"      python \"{ROOT / 'host' / 'win_usb_driver.py'}\" restore")
                if result == 0:
                    result = 70
    return result


def restore_previous_loader(args) -> int:
    """Restore /etc/A7R3PRE.PREV saved by an earlier upgrade (repeat-safe recovery)."""
    if os.name != "nt":
        raise Refuse("回滚 loader 仅支持 Windows")
    if not _is_admin():
        raise Refuse("需要管理员权限：请通过 一键固化.cmd 启动")
    python = sys.executable
    touched = False
    result = 1
    try:
        touched = True
        _run([python, "-u", str(ROOT / "host" / "win_usb_driver.py"), "auto-bind"],
             "自动绑定/确认相机 USB 驱动")
        before = inspect_camera_etc()
        if before["action"] == "refuse":
            raise Refuse(before["reason"])
        print(f"[*] 当前 /etc: {before['action']}（{before['reason']}）")
        # Need the backup copy's md5 before asking the user to wait.
        with _camera_sh() as (_D, _dev, sh):
            prev_md5_raw = sh("/bin/busybox md5sum /etc/A7R3PRE.PREV 2>/dev/null").strip()
        mprev = re.match(r"(?i)^([0-9a-f]{32})\s", prev_md5_raw)
        if not mprev:
            raise Refuse("没有找到有效的旧版备份 /etc/A7R3PRE.PREV（只有升级过的机器才有）")
        prev_md5 = mprev.group(1).lower()
        print(f"[*] 将恢复到升级前保存的 loader: md5={prev_md5}")
        prepare_ram_tmpfs()
        backup_dir = next_backup_dir()
        _run([python, "-u", str(ROOT / "tools" / "nf10_backup_a7r3a.py"),
              "--backup", str(backup_dir), "--confirm-a7r3a"], "回滚前只读备份 nflasha10")
        if not args.yes:
            print(f"[OK] 备份完成: {backup_dir}")
            ask_token("即将用 /etc/A7R3PRE.PREV 原子替换 /etc/A7R3PRE.SO，并确保 preload 指向它。", "YES")
        with _camera_sh() as (_D, _dev, sh):
            mounts = sh("/bin/busybox cat /proc/mounts").strip().splitlines()
            etc_entry = None
            for line in mounts:
                p = line.split()
                if len(p) >= 4 and p[1] == "/etc":
                    etc_entry = p
            if (not etc_entry or etc_entry[0] != "/dev/nflasha10" or
                    etc_entry[2] != "vfat" or "rw" not in etc_entry[3].split(",")):
                raise Refuse("回滚前 /etc 挂载校验失败；未写")
            tmps = [line.split() for line in mounts
                    if len(line.split()) >= 4 and line.split()[1] == "/tmp_bt"]
            if not tmps or tmps[-1][2] != "tmpfs":
                raise Refuse("回滚前 /tmp_bt 不是 tmpfs；未写")
            def rc_of(out: str):
                for line in reversed(out.strip().splitlines()):
                    if line.startswith("RC_"):
                        try:
                            return int(line[3:].strip())
                        except ValueError:
                            return None
                return None
            def md5_of(path: str):
                raw = sh(f"/bin/busybox md5sum {path} 2>/dev/null").strip()
                m = re.match(r"(?i)^([0-9a-f]{32})\s", raw)
                return m.group(1).lower() if m else None
            # Re-check that a foreign preload did not appear during backup.
            state_now = _inspect_camera_with_sh(sh)
            if state_now["action"] == "refuse":
                raise Refuse(state_now["reason"])
            if md5_of("/etc/A7R3PRE.PREV") != prev_md5:
                raise Refuse("备份期间 /etc/A7R3PRE.PREV 发生变化；停止回滚")
            sh("/bin/busybox rm -f /etc/A7R3PRE.NEW")
            if rc_of(sh("/bin/busybox cp /etc/A7R3PRE.PREV /etc/A7R3PRE.NEW; echo RC_$?")) != 0:
                raise Refuse("复制旧 loader 到 .NEW 失败；当前 /etc/A7R3PRE.SO 未改动")
            if md5_of("/etc/A7R3PRE.NEW") != prev_md5:
                sh("/bin/busybox rm -f /etc/A7R3PRE.NEW")
                raise Refuse("旧 loader 临时文件校验失败；未替换")
            if rc_of(sh("/bin/busybox mv -f /etc/A7R3PRE.NEW /etc/A7R3PRE.SO; echo RC_$?")) != 0:
                raise Refuse("旧 loader 改名替换失败；请保留现场")
            if md5_of("/etc/A7R3PRE.SO") != prev_md5:
                raise Refuse("回滚后 /etc/A7R3PRE.SO 校验失败；请用完整备份恢复")
            if state_now.get("preload_state") != "ours":
                sh("/bin/busybox rm -f /etc/ld.so.preload.NEW")
                if rc_of(sh(f"echo {PRELOAD_TEXT.strip()} > /etc/ld.so.preload.NEW; echo RC_$?")) != 0:
                    raise Refuse("回滚时写 preload 临时文件失败；loader 已恢复，但入口尚未启用")
                if sh("/bin/busybox cat /etc/ld.so.preload.NEW").strip() != PRELOAD_TEXT.strip():
                    raise Refuse("回滚时 preload 临时内容校验失败")
                if rc_of(sh("/bin/busybox mv -f /etc/ld.so.preload.NEW /etc/ld.so.preload; echo RC_$?")) != 0:
                    raise Refuse("回滚时启用 preload 失败；loader 已恢复，但入口尚未启用")
            sh("/bin/busybox sync")
        after = inspect_camera_etc()
        if after.get("dso_md5") != prev_md5 or after.get("preload_state") != "ours":
            raise Refuse("回滚后复读校验失败；请保留现场")
        print("[OK] 已恢复到 /etc/A7R3PRE.PREV 保存的旧版 loader；请拔 USB、插回 SD 并冷启动验证")
        result = 0
    finally:
        if touched:
            restore_rc = _restore_driver_or_fail(python)
            if restore_rc != 0:
                print("[!] 驱动还原未完成。请在管理员 PowerShell 运行：")
                print(f"      python \"{ROOT / 'host' / 'win_usb_driver.py'}\" restore")
                if result == 0:
                    result = 70
    return result


def uninstall_camera_entry(args) -> int:
    """Remove all files owned by one-click from /etc; never edits foreign preload."""
    if os.name != "nt":
        raise Refuse("卸载仅支持 Windows")
    if not _is_admin():
        raise Refuse("需要管理员权限：请通过 一键固化.cmd 启动")
    python = sys.executable
    touched = False
    result = 1
    try:
        touched = True
        _run([python, "-u", str(ROOT / "host" / "win_usb_driver.py"), "auto-bind"],
             "自动绑定/确认相机 USB 驱动")
        before = inspect_camera_etc()
        if before["action"] == "refuse":
            raise Refuse(before["reason"])
        print(f"[*] 当前 /etc: {before['action']}（{before['reason']}）")
        if before["action"] == "fresh":
            print("[OK] 相机 /etc 没有固化入口；无需卸载（不改写任何文件）")
            result = 0
        else:
            prepare_ram_tmpfs()
            backup_dir = next_backup_dir()
            _run([python, "-u", str(ROOT / "tools" / "nf10_backup_a7r3a.py"),
                  "--backup", str(backup_dir), "--confirm-a7r3a"], "卸载前只读备份 nflasha10")
            if not args.yes:
                print(f"[OK] 备份完成: {backup_dir}")
                ask_token(
                    "即将删除本工具在 /etc 的文件：/etc/ld.so.preload、/etc/A7R3PRE.SO、"
                    "/etc/A7R3PRE.NEW、/etc/A7R3PRE.PREV、相关 .NEW 临时文件。", "YES")
            with _camera_sh() as (_D, _dev, sh):
                mounts = sh("/bin/busybox cat /proc/mounts").strip().splitlines()
                etc_entry = None
                for line in mounts:
                    p = line.split()
                    if len(p) >= 4 and p[1] == "/etc":
                        etc_entry = p
                if (not etc_entry or etc_entry[0] != "/dev/nflasha10" or
                        etc_entry[2] != "vfat" or "rw" not in etc_entry[3].split(",")):
                    raise Refuse("卸载前 /etc 挂载校验失败；未写")
                now = _inspect_camera_with_sh(sh)
                if now["action"] == "refuse":
                    raise Refuse(now["reason"])
                # Only reserved names owned by this tool.  Never wildcard-remove.
                names = ["/etc/ld.so.preload", "/etc/A7R3PRE.SO", "/etc/A7R3PRE.NEW",
                         "/etc/A7R3PRE.PREV", "/etc/A7R3PRE.PREV.NEW",
                         "/etc/ld.so.preload.NEW"]
                for path in names:
                    sh(f"/bin/busybox rm -f {path}")
                sh("/bin/busybox sync")
            after = inspect_camera_etc()
            if after["action"] != "fresh":
                raise Refuse("卸载后仍检测到固化入口文件；请保留现场")
            print("[OK] 已移除本工具在 /etc 的固化文件；请拔 USB 并冷启动确认恢复原厂启动")
            result = 0
    finally:
        if touched:
            restore_rc = _restore_driver_or_fail(python)
            if restore_rc != 0:
                print("[!] 驱动还原未完成。请在管理员 PowerShell 运行：")
                print(f"      python \"{ROOT / 'host' / 'win_usb_driver.py'}\" restore")
                if result == 0:
                    result = 70
    return result


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="A7R3A 一键固化（写入相机 /etc，高风险）")
    ap.add_argument("--sd", help="SD 卡根目录（例如 E:\\）；默认自动检测可移动盘")
    ap.add_argument("--plugin", help="高级：指定要放入 SD 的 .so（默认使用实机验证稳定版）")
    ap.add_argument("--yes", action="store_true", help="高级：跳过确认提示（自动化；普通用户勿用）")
    ap.add_argument("--dry-run", action="store_true", help="只检查和说明，不写 SD、不改 USB 驱动")
    ap.add_argument("--skip-camera", action="store_true", help="只准备 SD，不连接相机")
    ap.add_argument("--restore-prev", action="store_true",
                    help="恢复升级前的 /etc/A7R3PRE.PREV 旧 loader（需要先做完整备份）")
    ap.add_argument("--uninstall", action="store_true",
                    help="移除本工具在 /etc 的固化文件，恢复原厂启动（先自动完整备份）")
    args = ap.parse_args(argv)

    print("=" * 70)
    print("A7R3A 一键固化  (fw1.00; 支持首次 / 重复固化 / 修复 / 恢复)")
    print("相机侧仅改 /etc/A7R3PRE.*、/etc/ld.so.preload*；缺失时可能新建空 /tmp_bt 目录")
    print("=" * 70)
    print("准备：相机开机并用数据线连电脑，USB=大容量存储；SD 卡可在电脑读卡器，")
    print("      也可留在相机里——Windows 给相机内 SD 分配盘符时脚本会自动使用。")
    print("需要：Windows 10/11、Python 3.8+、管理员权限（一键固化.cmd 会自动申请）")
    if not args.yes:
        if not sys.stdin.isatty():
            raise Refuse("非交互终端；请双击 一键固化.cmd，或高级用户加 --yes")
        ask_token(
            "高风险警告：本流程会把加载器持久写入相机 nflasha10 的 /etc 和 SD 卡，"
            "修改相机启动链。刷写失败、断电、SD 卡异常或误操作都可能导致相机无法启动、"
            "功能异常或失去保修；脚本会先做 nflasha10 全量备份并要求多次确认，但不提供任何保证。"
            "只做临时使用请改用一键注入（纯 RAM，不写 /etc）。本流程不碰 nflashB0/B1、nflasha5、分区表。"
            "仅在理解并接受上述风险后继续。",
            "AGREE")
    if args.restore_prev and args.uninstall:
        raise Refuse("--restore-prev 与 --uninstall 不能同时使用")
    if args.restore_prev:
        if args.dry_run:
            print("[DRY-RUN] --restore-prev 会先完整备份，再用 /etc/A7R3PRE.PREV 替换；未执行。")
            return 0
        return restore_previous_loader(args)
    if args.uninstall:
        if args.dry_run:
            print("[DRY-RUN] --uninstall 会先完整备份，再删除本工具在 /etc 的保留文件；未执行。")
            return 0
        return uninstall_camera_entry(args)
    plugin = Path(args.plugin).expanduser() if args.plugin else PLUGIN_DEFAULT
    fl4 = FL4_DEFAULT
    pb, fb = verify_artifacts(plugin, fl4)
    print(f"[OK] 安装包校验：插件 {plugin.name} ({len(pb)} B)，FL4 {fl4.name} ({len(fb)} B)")

    sd_root = select_sd(args.sd)
    pdir = sd_root / PERSIST_DIR
    print(f"[*] 目标 SD: {sd_root}  ({pdir})")
    plan = assess_sd(pdir, pb, fb)
    print(f"[*] SD 判定: {plan['action']} — {plan['reason']}")
    if plan["action"] == "refuse":
        raise Refuse(plan["reason"])
    if args.dry_run:
        print("[DRY-RUN] 未写 SD，也未连接/改驱动。")
        if args.skip_camera:
            return 0
        print("[DRY-RUN] 完整流程接下来会：绑定 USB 驱动 → 检查或安装 /etc 加载器 → 还原驱动。")
        return 0
    if plan["action"] in ("fresh", "update") and not args.yes:
        if plan["action"] == "fresh":
            ask_token("即将写 SD 槽 A（payload 先写，manifest 最后写）。", "YES")
        else:
            ask_token(
                f"即将把新包写入 SD 的另一槽 {plan['slot']} seq={plan['seq']}；"
                f"当前正常槽 {plan['base_slot']} 与 STATE.BIN 不动，作为回滚保险。", "YES")
    apply_sd_plan(pdir, plan, pb, fb)
    if args.skip_camera:
        print("[OK] 仅完成 SD 准备（--skip-camera），未连接相机。")
        return 0
    rc = check_camera_driver_flow(args, plugin, fl4)
    if rc == 0:
        print("""
================ 一键固化成功 ================
下一步（照做即可）：
 1. 关闭相机并拔掉 USB 线（SD 卡若在读卡器，把它插回相机；一直在相机里则不用）。
 2. 拔相机电池等 10 秒再装回（必须冷启动，不能只按开机/软重启）。
 3. 开机时先不要接 USB；新版自动触发 loader 约 5 秒后开始等待 SD/Fsys 就绪，
    每秒重试，最长 300 秒；成功后等 1.5 秒再加载 FL4 和插件。
    **不需要原厂「认证标识」/「一键固化」入口**（国行菜单没有这一项是正常的）。
 4. 等约 30–60 秒后按 MENU，出现第 7 类「拓展菜单」即成功；最长可等 5 分钟。
    失败或超时安全停止，不要因 30 秒没出来就反复拔电池。
以后每次冷启动都会自动尝试加载（最长 5 分钟）；可用 SD `DISABLE` 或 --uninstall 停用。
重复运行本脚本 = 重复固化：同版跳过；旧版/残缺自动备份后修复；远端/未知 preload 会拒绝。
回滚/卸载：见 docs/ONE-CLICK-PERSIST.md；可运行 --restore-prev 或 --uninstall。
""")
    return rc


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Refuse as exc:
        print(f"\n[X] 已停止：{exc}", file=sys.stderr)
        raise SystemExit(2)
