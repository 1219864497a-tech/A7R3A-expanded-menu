#!/usr/bin/env python3
"""Windows libusb-win32 driver manager for Sony A7R3A (GPL-3.0).

One-click injection flow (since 2026-12-31): pin a clean driver ownership
baseline while the camera is on native USBSTOR, launch the bundled Zadig 2.8
for a manual `libusb-win32` **1.2.7.3** bind of Sony Mass Storage
(`054C:0D99`), verify the binding with a read-only libusb probe, inject, then
restore native Windows `USBSTOR` and remove every temporary Sony
`libusb-win32` INF package installed after that baseline via `pnputil`.
The Service Mode node (`054C:0336` / `054C:02A9`) is still bound from inside
the injector's wait loop with bundled `wdi-simple.exe` (libwdi, 1.4.0) — that
path is the only one where 1.4.0 works; binding MSC with 1.4.0 makes
`libusb_open` fail with Access denied on this machine.

All device and driver store detection is locale-independent (JSON / INF text).
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
SDK_DIR = TOOLS_DIR.parent

try:
    from usb_runtime import install_bundled_libusb_backend

    install_bundled_libusb_backend()
except Exception:
    # Offline/status helpers must stay importable without pyusb.
    pass

WDI_SIMPLE_EXE = TOOLS_DIR / "win_driver" / "wdi-simple.exe"
WDI_SIMPLE_SHA256 = "53D32227AE79B757476F628E0703583DF1C720ECB0216E7DD295A7EA496F91E8"
# Zadig 2.8（libwdi v1.5.0 资产）。MSC 节点必须用它绑：项目自带的 wdi-simple 1.5.1
# 会装 libusb-win32 1.4.0，在本机实测打不开（libusb_open -> ACCESS）。
ZADIG_EXE = TOOLS_DIR / "win_driver" / "zadig-2.8.exe"
ZADIG_SHA256 = "20E4CD7B6768718848F603FE928F36E207DC5CA96FC9DB7085D841410D0ABAE4"
ZADIG_URL = "https://github.com/pbatard/libwdi/releases/download/v1.5.0/zadig-2.8.exe"
# Zadig 2.8（libwdi 1.5.0）带的是 libusb-win32 **1.2.7.3**；这份包是在已经用 Zadig 绑过一次的
# 机器上从驱动库导出的（INF+CAT+SYS+DLL），一键注入用它自动绑 MSC 节点。
# libwdi 1.5.1 自带的 1.4.0 在本机 libusb_open 恒为 Access denied，
# 只用于 Service Mode(0336) 的补绑——那条路实测可用。
LIBUSB1273_DIR = TOOLS_DIR / "win_driver" / "drv" / "libusb-win32-1.2.7.3"
LIBUSB1273_INF = LIBUSB1273_DIR / "ilce-7rm3a.inf"
LIBUSB1273_VERSION = "1.2.7.3"
LIBUSB1273_SHA256 = {
    "ilce-7rm3a.inf": "7C7A29F577B444936AF265C8BD13E59A93771E43D0338620A617E1EBEFDDCC50",
    "ILCE-7RM3A.cat": "802F6097DC8943B95BA6096852CDDA4EC54ACD2461D04E1AFFE14026A14442A5",
    "amd64/libusb0.sys": "F5B6360ECC9CB4C3F7CFECEE0A989C67A6DB85866B5735E86854BA13470C792B",
    "amd64/libusb0.dll": "4B9BD625DB0C027F8B5FDA8178836CA6920F144562118E9C64277E1B4591EFDB",
    "amd64/libusbk.dll": "0690CD87D0069EDAC3A867E0B51F379AFA77159EDA3B45CD02740FC6AFB546D8",
    "x86/libusb0_x86.dll": "241F333C701B47589CD376C2CAEF102ED2DF3FB0B36E480041953FD7959391B3",
}
A7R3A_MSC_PID = 0x0D99
BACKUP_FILE = SDK_DIR / "build" / "driver_backup.json"
WINDOWS_INF_DIR = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "INF"

SONY_VID = 0x054C
A7R3_MSC_PID = 0x0BFF      # ILCE-7RM3（非 A）。A7R3A 的 0x0D99 不参与这里的选择逻辑：
                           # msc_devs 是按 class/service 匹配的，这个常量只用于多设备时的排序。
SENSER_PIDS = (0x0336, 0x02A9)
KNOWN_LIBUSB_PROVIDERS = ("libusb-win32", "libusb0", "libusbk", "libwdi")
LIBUSB_SERVICES = ("libusb0", "libusbk", "winusb")
LIBUSB_WIN32_CLASS_GUID = "{EB781AAF-9C70-4523-A5DF-642A87ECA567}"
LIBUSBK_CLASS_GUID = "{ECFB0CFD-74C4-4F52-BBF7-343461CD72AC}"
_NON_CAMERA_CLASSES = ("wpd", "hidclass", "media", "audioendpoint", "bluetooth", "net", "ports")
_NON_CAMERA_SERVICES = ("hidusb", "wudfwpdmtp", "bthusb")

_HIDDEN_SUBPROCESS_KW: dict = (
    {"creationflags": getattr(subprocess, "CREATE_NO_WINDOW", 0)}
    if sys.platform == "win32"
    else {}
)

_WDI_ERROR_NAMES: dict[int, str] = {
    -1: "WDI_ERROR_IO (Input/Output error)",
    -2: "WDI_ERROR_INVALID_PARAM (Invalid parameter)",
    -3: "WDI_ERROR_ACCESS (Access denied)",
    -4: "WDI_ERROR_NO_DEVICE (No such device)",
    -5: "WDI_ERROR_NOT_FOUND (Not found)",
    -6: "WDI_ERROR_BUSY (Resource busy)",
    -7: "WDI_ERROR_TIMEOUT (Operation timed out)",
    -8: "WDI_ERROR_OVERFLOW (Overflow)",
    -9: "WDI_ERROR_PENDING_INSTALLATION (Another installation pending)",
    -10: "WDI_ERROR_INTERRUPTED (Interrupted)",
    -11: "WDI_ERROR_RESOURCE (Could not allocate resource)",
    -12: "WDI_ERROR_NOT_SUPPORTED (Not supported)",
    -13: "WDI_ERROR_EXISTS (Already exists)",
    -14: "WDI_ERROR_USER_CANCEL (Cancelled by user)",
    -15: "WDI_ERROR_NEEDS_ADMIN (Needs administrator privileges)",
    -16: "WDI_ERROR_WOW64 (WOW64 mismatch)",
    -17: "WDI_ERROR_INF_SYNTAX (Invalid INF syntax)",
    -18: "WDI_ERROR_CAT_MISSING (Missing CAT file)",
    -19: "WDI_ERROR_UNSIGNED (Driver unsigned / policy rejected)",
    -99: "WDI_ERROR_OTHER (Other error)",
}


def _format_wdi_exit(rc: int) -> str:
    signed = rc - 0x100000000 if rc >= 0x80000000 else rc
    name = _WDI_ERROR_NAMES.get(signed)
    if name:
        return f"{signed} / {name}"
    return f"{signed} (raw={rc})"


def is_windows() -> bool:
    return sys.platform == "win32"


def is_admin() -> bool:
    if not is_windows():
        return True
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


def require_admin(action_desc: str = "自动切换/还原 Windows USB 驱动") -> None:
    if not is_windows():
        return
    if not is_admin():
        raise PermissionError(
            f"{action_desc}需要 Windows 管理员权限。\n"
            "请双击根目录的 `一键注入拓展菜单.bat`（会自动请求 UAC 提权），"
            "或右键“以管理员身份运行”终端后重试。"
        )


def _decode_inf_text(raw: bytes) -> str:
    if raw.startswith(b"\xff\xfe") or raw.startswith(b"\xfe\xff"):
        return raw.decode("utf-16", errors="replace")
    if b"\x00" in raw[:256]:
        return raw.decode("utf-16-le", errors="replace")
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("latin-1", errors="replace")


def list_sony_pnp_devices(present_only: bool = True) -> list[dict]:
    """Query Windows PnP Sony USB devices as normalized dicts (locale-independent)."""
    if not is_windows():
        return []
    pnp_src = "Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue" if present_only else "Get-PnpDevice -ErrorAction SilentlyContinue"
    ps_cmd = (
        "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8; "
        f"{pnp_src} | Where-Object {{ $_.InstanceId -match '^USB\\\\VID_054C&PID_' }} "
        "| Select-Object Present,Status,Class,FriendlyName,InstanceId,Service "
        "| ConvertTo-Json -Compress"
    )
    res = subprocess.run(
        ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", ps_cmd],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=20,
        **_HIDDEN_SUBPROCESS_KW,
    )
    out = res.stdout.strip()
    if not out:
        return []
    try:
        parsed = json.loads(out)
    except json.JSONDecodeError:
        return []
    items = [parsed] if isinstance(parsed, dict) else list(parsed)
    result: list[dict] = []
    for item in items:
        inst = str(item.get("InstanceId") or "")
        m = re.search(r"VID_([0-9A-Fa-f]{4})&PID_([0-9A-Fa-f]{4})", inst)
        if not m:
            continue
        status = str(item.get("Status") or "")
        status_upper = status.upper()
        service = str(item.get("Service") or "")
        cls = str(item.get("Class") or "")
        # Newly enumerated driverless devices (e.g. 054C:0336) have Present=True and Status='Error'.
        present = bool(item["Present"]) if "Present" in item else (status_upper in ("OK", "ERROR", "DEGRADED"))
        result.append(
            {
                "vid": int(m.group(1), 16),
                "pid": int(m.group(2), 16),
                "instance_id": inst,
                "status": status,
                "status_upper": status_upper,
                "present": present,
                "class_name": cls,
                "friendly_name": str(item.get("FriendlyName") or ""),
                "service": service,
                "service_lower": service.lower(),
            }
        )
    return result


def find_sony_libusb_infs(pids: set[int] | None = None) -> list[dict]:
    """Scan C:\\Windows\\INF\\oem*.inf directly (locale-independent) for Sony libusb-win32 / libusbK / libwdi INFs."""
    if not is_windows() or not WINDOWS_INF_DIR.is_dir():
        return []
    found: list[dict] = []
    for inf_path in sorted(WINDOWS_INF_DIR.glob("oem*.inf")):
        try:
            text = _decode_inf_text(inf_path.read_bytes())
        except OSError:
            continue
        low = text.lower()
        if "vid_054c&pid_" not in low:
            continue
        is_libusb = (
            LIBUSB_WIN32_CLASS_GUID.lower() in low
            or LIBUSBK_CLASS_GUID.lower() in low
            or "libusb-win32" in low
            or "libusb0.sys" in low
            or "libusbk.sys" in low
            or "libusbk" in low
            or "libwdi" in low
        )
        if not is_libusb:
            continue
        inf_pids = {int(x, 16) for x in re.findall(r"vid_054c&pid_([0-9a-f]{4})", low)}
        if pids is not None and not (inf_pids & pids):
            continue
        name_m = re.search(r'(?im)^\s*DeviceName\s*=\s*"([^"]+)"', text)
        prov_m = re.search(r'(?im)^\s*Provider\s*=\s*"([^"]+)"', text)
        found.append(
            {
                "published_name": inf_path.name,
                "path": str(inf_path),
                "pids": sorted(inf_pids),
                "device_name": name_m.group(1) if name_m else "",
                "provider": prov_m.group(1) if prov_m else "",
            }
        )
    return found


def _sony_inf_driver_versions() -> list[tuple[dict, str]]:
    """已安装的 Sony libusb INF 及其 DriverVer 版本串（用于区分 1.2.7.3 / 1.4.0）。"""
    out: list[tuple[dict, str]] = []
    for info in find_sony_libusb_infs():
        try:
            text = _decode_inf_text(Path(info["path"]).read_bytes())
        except OSError:
            out.append((info, ""))
            continue
        m = re.search(r"(?im)^\s*DriverVer\s*=\s*[^,\r\n]+,\s*([0-9][0-9.]*)", text)
        out.append((info, m.group(1) if m else ""))
    return out


def probe_libusb_device(pid: int, vid: int = SONY_VID) -> tuple[bool, str]:
    """用注入器同一条 pyusb 路径打开设备（Windows 上最终走 libusb0 后端）。

    这是唯一能证明“驱动版本真的能用”的检查：libusb-win32 1.4.0 装得上、设备也显示
    OK，但 libusb_open 会 Access denied —— 只看 PnP 状态会漏掉这种情况。
    """
    try:
        import usb.core
    except Exception as exc:  # pyusb 缺失（.toolchain 不在 sys.path 等）
        return False, f"pyusb 不可用: {exc}"
    try:
        dev = usb.core.find(idVendor=vid, idProduct=pid)
    except Exception as exc:
        return False, f"libusb 枚举失败: {exc}"
    if dev is None:
        return False, "libusb 看不到设备"
    try:
        dev.set_configuration()
    except Exception as exc:
        text = str(exc).lower()
        if "already" not in text and "busy" not in text:
            return False, f"libusb 打开失败: {exc}"
    return True, f"bus {dev.bus} / addr {dev.address}"


def probe_libusb_device_fresh(pid: int, timeout: float = 15.0) -> tuple[bool, str]:
    """Probe in a new Python process.

    Right after pnputil binds the bundled driver, the first open in the
    process that installed it can fail with errno 13 Access denied.  libusb's
    context then caches that failed state: retrying in the same process keeps
    failing, while a fresh process opens the device immediately.  Use a child
    process for the final probe so automatic binding does not depend on that
    stale in-process cache.  This is read-only and installs no driver.
    """
    code = (
        "import sys; "
        "sys.path.insert(0, sys.argv[1]); "
        "import win_usb_driver as W; "
        "ok, why = W.probe_libusb_device(int(sys.argv[2])); "
        "print(why); "
        "raise SystemExit(0 if ok else 1)"
    )
    try:
        res = subprocess.run(
            [sys.executable, "-B", "-c", code, str(TOOLS_DIR), str(pid)],
            cwd=str(SDK_DIR),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
            **_HIDDEN_SUBPROCESS_KW,
        )
    except subprocess.TimeoutExpired:
        return False, f"fresh-process probe timed out after {timeout:g}s"
    lines = [line.strip() for line in res.stdout.splitlines() if line.strip()]
    why = lines[-1] if lines else (res.stderr.strip() or f"probe exit={res.returncode}")
    return res.returncode == 0, why


def install_libusb_1273(pid: int = A7R3A_MSC_PID, timeout: int = 180) -> None:
    """安装随包的 libusb-win32 1.2.7.3（Zadig 2.8 同款），并确认 libusb 真的能打开设备。"""
    require_admin("安装临时 libusb-win32 1.2.7.3 驱动")
    if not LIBUSB1273_INF.is_file():
        raise FileNotFoundError(
            f"缺少随包的 libusb-win32 1.2.7.3 驱动包: {LIBUSB1273_INF}\n"
            "首次使用请用 host\\win_driver\\zadig-2.8.exe 手动绑一次（它会登记驱动签名证书），"
            "之后本工具就能全自动。"
        )
    verify_libusb1273_package()
    _ensure_driver_backup()

    print(f"[*] 安装随包 libusb-win32 {LIBUSB1273_VERSION} 到 0x{SONY_VID:04X}:0x{pid:04X} ...")
    res = subprocess.run(
        ["pnputil", "/add-driver", str(LIBUSB1273_INF), "/install"],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
        **_HIDDEN_SUBPROCESS_KW,
    )
    if res.returncode != 0:
        detail = (res.stdout + "\n" + res.stderr).strip()
        raise RuntimeError(
            f"pnputil 安装 libusb-win32 {LIBUSB1273_VERSION} 失败 (exit={res.returncode})。\n"
            "若这台机器从未用 Zadig 绑过，请先用随包 Zadig 2.8 手动绑一次"
            "（它会登记驱动签名证书），之后就能全自动。\n"
            + detail
        )

    deadline = time.time() + 20.0
    bound = False
    while time.time() < deadline:
        for d in list_sony_pnp_devices():
            if (
                d["present"]
                and d["vid"] == SONY_VID
                and d["pid"] == pid
                and d["service_lower"] == "libusb0"
                and d.get("status_upper", str(d["status"]).upper()) == "OK"
            ):
                bound = True
                break
        if bound:
            break
        time.sleep(0.5)
    if not bound:
        raise RuntimeError(
            f"驱动包装好了，但 0x{pid:04X} 没有变成 libusb0（Status 不是 OK）。"
            "拔插一次相机或跑 test.ps1 -Status 看当前状态。"
        )

    # The first open in this process can fail with errno 13 Access denied (the
    # failed libusb context is cached in-process). Probe in fresh child
    # processes; on this machine the first fresh probe succeeds right away.
    # Retry only the read-only probe (no reinstall, no extra driver package).
    probe_deadline = time.time() + 30.0
    attempts = 0
    while True:
        attempts += 1
        ok, why = probe_libusb_device_fresh(pid)
        if ok:
            break
        if time.time() >= probe_deadline:
            raise RuntimeError(
                f"驱动已绑定，但 libusb 在 30 秒内仍打不开 0x{pid:04X}：{why}\n"
                f"已尝试 {attempts} 次。若仍提示 Access denied，请拔插一次相机后重试；"
                "若提示的不是 1.2.7.3，用随包 Zadig 2.8 手动 Replace Driver 一次。"
            )
        if attempts == 1:
            print("[*] 驱动已绑定，libusb 接口尚未就绪，等待后自动重试...")
        time.sleep(0.5)
    if attempts > 1:
        print(f"[*] libusb 接口重试 {attempts} 次后就绪")
    print(f"[+] 0x{SONY_VID:04X}:0x{pid:04X} 已绑定 libusb-win32 {LIBUSB1273_VERSION}（{why}）")


def snapshot_driver_state() -> dict:
    return {
        "timestamp": int(time.time()),
        "devices": list_sony_pnp_devices(),
        "libusb_infs": find_sony_libusb_infs(),
    }


def save_backup(state: dict | None = None, overwrite: bool = False) -> Path:
    BACKUP_FILE.parent.mkdir(parents=True, exist_ok=True)
    # The backup is an ownership baseline: the packages present before this
    # tool changed anything.  Never overwrite it from a later call in the same
    # (possibly crashed) session, otherwise tool-installed packages would
    # become "pre-existing" and could never be restored.
    if BACKUP_FILE.is_file() and not overwrite:
        return BACKUP_FILE
    data = state if state is not None else snapshot_driver_state()
    text = json.dumps(data, ensure_ascii=False, indent=2)
    # Atomic replace: a crash mid-write must not leave a truncated baseline
    # that load_backup() reads as "no backup" while packages are installed.
    tmp = BACKUP_FILE.with_name(BACKUP_FILE.name + f".tmp{os.getpid()}")
    try:
        tmp.write_text(text, encoding="utf-8")
        os.replace(tmp, BACKUP_FILE)
    finally:
        try:
            if tmp.exists():
                tmp.unlink()
        except OSError:
            pass
    return BACKUP_FILE


def clear_backup() -> None:
    try:
        if BACKUP_FILE.is_file():
            BACKUP_FILE.unlink()
    except OSError:
        pass


def load_backup() -> dict | None:
    try:
        data = json.loads(BACKUP_FILE.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    return data if isinstance(data, dict) else None


def _ensure_driver_backup() -> dict:
    """Pin the driver-store state from before this tool's first modification."""
    if BACKUP_FILE.exists():
        existing = load_backup()
        if existing is not None and _backup_baseline_names(existing) is not None:
            return existing
        # Do NOT replace a damaged/unrecognised baseline with a fresh snapshot:
        # that snapshot could contain packages this tool installed in an
        # earlier (crashed) session, making them "pre-existing" forever.
        raise RuntimeError(
            f"驱动所有权基线文件损坏或格式不受支持: {BACKUP_FILE}\n"
            "为避免把本工具此前安装的驱动包误当作原有驱动（从而永远无法自动还原），拒绝覆盖它。\n"
            "请先用设备管理器 / Zadig 手动还原相机驱动，确认没有本工具残留的 Sony libusb-win32 "
            "驱动包后，删除该基线文件再重试。"
        )
    state = snapshot_driver_state()
    save_backup(state, overwrite=True)
    return state


def _backup_baseline_names(backup: dict | None) -> set[str] | None:
    """Return the lower-cased package names of a well-formed baseline, else None.

    ``None`` means "ownership cannot be proven" and must never be treated as
    an empty baseline (which would make every current package "ours").
    """
    if not isinstance(backup, dict):
        return None
    raw = backup.get("libusb_infs")
    if not isinstance(raw, list):
        return None
    names: set[str] = set()
    for item in raw:
        # Every entry of a real snapshot has a published_name.  A partial or
        # damaged list must invalidate the baseline instead of silently
        # shrinking it (which would make unrelated packages look "ours").
        if not isinstance(item, dict):
            return None
        name = item.get("published_name")
        if not isinstance(name, str) or not name.strip():
            return None
        names.add(name.strip().lower())
    return names


def driver_packages_to_restore(current_infos: list[dict], backup: dict | None) -> list[dict]:
    """Return only packages introduced after the saved ownership baseline.

    Missing/unreadable backup data deliberately returns an empty list.  The
    old behaviour deleted every Sony VID_054C libusb/libwdi INF on the machine,
    which could break unrelated Sony devices and drivers installed by other
    applications.  With no baseline there is no safe automatic deletion.
    """
    baseline = _backup_baseline_names(backup)
    if baseline is None:
        return []
    selected: list[dict] = []
    for info in current_infos:
        if not isinstance(info, dict):
            continue
        name = str(info.get("published_name") or "").strip()
        if not name:
            continue
        if name.lower() not in baseline:
            selected.append(info)
    return selected


def _sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest().upper()


def verify_bundled_binary(path: Path, expected_sha256: str, label: str) -> None:
    """Refuse to execute a bundled admin helper unless its bytes are pinned."""
    if not path.is_file():
        raise FileNotFoundError(f"缺少随包 {label}: {path}")
    actual = _sha256_file(path)
    if actual != expected_sha256.upper():
        raise RuntimeError(
            f"随包 {label} 的 SHA-256 不匹配，拒绝以管理员权限执行。\n"
            f"  expected: {expected_sha256.upper()}\n  actual:   {actual}"
        )


def verify_libusb1273_package() -> None:
    for rel, expected in LIBUSB1273_SHA256.items():
        verify_bundled_binary(LIBUSB1273_DIR / rel, expected, f"libusb-win32 {LIBUSB1273_VERSION} / {rel}")


def install_libusb0_for_pid(
    vid: int,
    pid: int,
    device_name: str,
    timeout: int = 120,
) -> None:
    """用随包 wdi-simple.exe（libwdi 1.5.1，libusb-win32 1.4.0）补绑 **Service Mode** 节点。

    仅用于相机切到 0x0336 之后：这条路上 1.4.0 实测可用；MSC 节点不走这里，
    走 install_libusb_1273()（1.4.0 绑 MSC 会 libusb_open Access denied）。
    """
    require_admin("安装临时 libusb-win32 驱动")
    if not WDI_SIMPLE_EXE.is_file():
        raise FileNotFoundError(f"缺少 Windows 驱动工具: {WDI_SIMPLE_EXE}")
    verify_bundled_binary(WDI_SIMPLE_EXE, WDI_SIMPLE_SHA256, "wdi-simple.exe")
    _ensure_driver_backup()

    inf_name = f"a7r3_temp_{vid:04x}_{pid:04x}.inf"
    print(f"[*] 正在为 USB 设备 0x{vid:04x}:0x{pid:04x} 安装临时 libusb-win32 驱动...")
    with tempfile.TemporaryDirectory(prefix="a7r3_wdi_") as tmp_dir:
        tmp_root = Path(tmp_dir).resolve()
        staged_exe = tmp_root / "wdi-simple.exe"
        drv_dir = tmp_root / "drv"
        drv_dir.mkdir(parents=True, exist_ok=True)
        # Copy content only so Windows MIC Low Mandatory Label / MOTW from the repo/download folder is not inherited.
        shutil.copyfile(WDI_SIMPLE_EXE, staged_exe)
        # Re-check the copy that is actually executed (the repo path could be
        # swapped between the first verification and the copy).
        verify_bundled_binary(staged_exe, WDI_SIMPLE_SHA256, "staged wdi-simple.exe")
        cmd = [
            str(staged_exe),
            "--vid", f"0x{vid:04x}",
            "--pid", f"0x{pid:04x}",
            "--type", "1",  # WDI_LIBUSB0 (libusb-win32)
            "--name", device_name,
            "--inf", inf_name,
            "--dest", str(drv_dir),
            "--timeout", "60000",
            "--log", "0",
        ]
        res = subprocess.run(
            cmd,
            cwd=str(tmp_root),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
            **_HIDDEN_SUBPROCESS_KW,
        )

    # 2026-12-28: on the first one-click run after a cold boot the 0336
    # Service-Mode node sometimes appears without its new libusb0 binding
    # within the old 15 s window (wdi-simple returned success, then the
    # device was briefly gone).  Give Windows 45 s to settle before failing.
    deadline = time.time() + 45.0
    bound = False
    while time.time() < deadline:
        devs = list_sony_pnp_devices()
        if any(
            d["present"]
            and d.get("status_upper", str(d["status"]).upper()) == "OK"
            and d["vid"] == vid
            and d["pid"] == pid
            and d["service_lower"] == "libusb0"
            for d in devs
        ):
            bound = True
            break
        time.sleep(0.5)

    if res.returncode != 0 and not bound:
        detail = (res.stdout + "\n" + res.stderr).strip()
        raise RuntimeError(
            f"wdi-simple.exe 安装 0x{vid:04x}:0x{pid:04x} 驱动失败 (exit={_format_wdi_exit(res.returncode)})"
            + (f":\n{detail}" if detail else "")
        )
    if not bound:
        raise RuntimeError(f"驱动安装返回完成，但未检测到 0x{vid:04x}:0x{pid:04x} 绑定到 libusb0。")
    print(f"[+] 0x{vid:04x}:0x{pid:04x} 已绑定临时 libusb-win32 驱动。")


def zadig_hint(pid: int | None = None) -> str:
    """自动绑定失败时的兜底：用随包 Zadig 2.8 手动绑定。"""
    exe = ZADIG_EXE
    pidtxt = f"0x{pid:04X}" if pid else "0x0D99"
    lines = [
        "自动绑定驱动失败。请用随包 Zadig 2.8 手动绑定",
        f"libusb-win32 {LIBUSB1273_VERSION}（当前一键注入也会先引导这一步）。",
        "",
        f"  1) 双击（右键 → 以管理员身份运行）: {exe}",
        "  2) 菜单 Options → 勾选 List All Devices",
        f"  3) 下拉选 Sony 相机（VID 054C / PID {pidtxt}）",
        f"  4) 驱动栏选 libusb-win32 (v{LIBUSB1273_VERSION})，点 Replace Driver",
        "  5) 绑定完成后关闭 Zadig，回到这里重新运行 一键注入.cmd",
        "",
        "装好后相机不会出现在「我的电脑」里，属正常；注入结束会自动还原成原生驱动。",
    ]
    if not exe.is_file():
        lines.insert(1, f"[!] 找不到随包的 Zadig：{exe}")
        lines.insert(2, f"    可从 {ZADIG_URL} 下载，SHA256 应为 {ZADIG_SHA256}")
    return "\n".join(lines)


def verify_zadig_binary() -> bool:
    """Check the bundled Zadig's pinned SHA-256 (size alone proves nothing)."""
    if not ZADIG_EXE.is_file():
        return False
    try:
        return _sha256_file(ZADIG_EXE) == ZADIG_SHA256.upper()
    except OSError:
        return False


def ensure_camera_driver_for_entry() -> dict:
    """确保相机当前 USB 节点被 libusb 接管（不够就自动装驱动）。

    - MSC（0x0D99）：没绑、或绑的不是 1.2.7.3 → 装随包 libusb-win32 1.2.7.3；
    - Service Mode（0x0336 / 0x02A9）：没绑 → 用随包 wdi-simple 补绑（1.4.0，实测可用）。
    """
    require_admin("检查/自动绑定相机 USB 驱动")
    present = [d for d in list_sony_pnp_devices() if d["present"]]
    if not present:
        raise RuntimeError(
            "未检测到已连接的 Sony 相机。\n"
            "请确认相机已开机、使用数据线直连电脑，"
            "且相机 MENU -> 设置 -> USB连接 设为「大容量存储 (Mass Storage)」。"
        )
    # Pin the pre-tool state before any branch below can install/uninstall.
    _ensure_driver_backup()

    for d in present:
        if d["pid"] in SENSER_PIDS:
            status_up = d.get("status_upper", str(d["status"]).upper())
            if d["service_lower"] in LIBUSB_SERVICES and status_up == "OK":
                print(f"[*] 服务模式设备 0x054C:0x{d['pid']:04X} 已使用 {d['service']}。")
                ok, why = probe_libusb_device(d["pid"])
                print(("[+] 服务模式 libusb 可用（" + why + "）") if ok
                      else ("[!] 服务模式 libusb 打不开：" + why))
            else:
                cur_drv = d["service"] or "无驱动"
                print(f"[*] 服务模式设备 0x054C:0x{d['pid']:04X} 当前驱动为 {cur_drv} (Status={d['status']})，正在切换为 libusb-win32...")
                install_libusb0_for_pid(SONY_VID, d["pid"], "Sony ILCE-7RM3A Service Mode (Temp libusb)")
            return {"mode": "senser", "pid": d["pid"]}

    msc_devs = [
        d for d in present
        if d["class_name"].lower() not in _NON_CAMERA_CLASSES
        and d["service_lower"] not in _NON_CAMERA_SERVICES
        and "mtp" not in d["service_lower"]
        and (
            d["service_lower"] in ("usbstor",) + LIBUSB_SERVICES
            or d["class_name"].lower() in ("usb", "libusb-win32 devices", "libusbk usb devices", "usbdevice")
            or (d["pid"] == A7R3_MSC_PID and not d["service_lower"])
        )
    ]
    msc_devs.sort(key=lambda d: 0 if d["pid"] == A7R3_MSC_PID else 1)
    if msc_devs:
        d = msc_devs[0]
        pid = d["pid"]
        status_up = d.get("status_upper", str(d["status"]).upper())

        if d["service_lower"] == "libusb0" and status_up == "OK":
            ok, why = probe_libusb_device(pid)
            if ok:
                print(f"[*] 大容量存储 0x054C:0x{pid:04X} 已绑定 libusb-win32（{why}）。")
                return {"mode": "msc", "pid": pid, "driver": "libusb0"}
            # An old/broken binding (typically libwdi 1.4.0) must only be
            # removed when this tool installed it in an earlier session.
            # A pre-existing package belongs to the user; deleting all Sony
            # libusb INFs to "fix" one camera can break another device.
            owned = driver_packages_to_restore(find_sony_libusb_infs(), load_backup())
            if not owned:
                raise RuntimeError(
                    f"相机已绑定 libusb，但打不开设备（{why}）。\n"
                    "这个驱动包不是本工具此前安装的（没有可证明的所有权记录），"
                    "因此不会自动删除其它 Sony 设备的驱动包。\n"
                    "请先用 Zadig 2.8 对这台相机 Replace Driver 为 libusb-win32 "
                    f"{LIBUSB1273_VERSION}，或由你手动卸载旧的 libusb0 包后再重试。"
                )
            print(
                f"[!] 已绑定 libusb，但打不开设备（{why}）；"
                f"仅还原本工具此前安装的驱动包，然后改绑 {LIBUSB1273_VERSION} ...",
                file=sys.stderr,
            )
            res = restore_all_sony_drivers(verbose=True)
            if res.get("errors") or res.get("remaining"):
                raise RuntimeError(
                    "无法完整移除本工具此前安装的旧 libusb-win32 驱动包；"
                    "为避免新旧驱动包叠加，本次不再继续自动绑定。\n"
                    f"仍残留: {', '.join(str(x.get('published_name')) for x in res.get('remaining', [])) or '(见上方错误)'}\n"
                    "请根据上方 pnputil 错误处理，或手动在设备管理器中恢复原生驱动后重试。"
                )
            time.sleep(1.5)

        cur_drv = d["service"] or "无驱动"
        print(f"[*] 大容量存储 0x054C:0x{pid:04X} 当前驱动为 {cur_drv}（Status={d['status']}），"
              f"自动绑定 libusb-win32 {LIBUSB1273_VERSION} ...")
        try:
            install_libusb_1273(pid)
        except Exception as exc:
            raise RuntimeError(f"{exc}\n\n{zadig_hint(pid)}") from exc
        return {"mode": "msc", "pid": pid, "driver": "libusb0"}

    if any("mtp" in d["service_lower"] or d["class_name"].upper() == "WPD" for d in present):
        raise RuntimeError(
            "检测到相机当前处于 MTP 模式。\n"
            "请在相机 MENU -> 设置(黄箱子) -> USB连接 改为「大容量存储 (Mass Storage)」后重试。"
        )

    desc = ", ".join(f"0x{d['pid']:04X}({d['service'] or '无驱动'}/Status={d['status']})" for d in present)
    raise RuntimeError(f"检测到未知状态的 Sony USB 设备: {desc}")


def ensure_service_mode_driver_ready(seen_pids: set[int] | None = None) -> bool:
    """Called during MSC -> Service Mode transition: auto-bind libusb0 if 0336/02A9 appears unbound."""
    if not is_windows():
        return False
    present = [d for d in list_sony_pnp_devices() if d["present"] and d["pid"] in SENSER_PIDS]
    for d in present:
        status_up = d.get("status_upper", str(d["status"]).upper())
        if d["service_lower"] in LIBUSB_SERVICES and status_up == "OK":
            return True
        if seen_pids is not None and d["pid"] in seen_pids:
            continue
        if not is_admin():
            return False
        if seen_pids is not None:
            seen_pids.add(d["pid"])
        cur_drv = d["service"] or "无驱动"
        print(f"[*] 检测到新进入 Service Mode 的设备 0x054C:0x{d['pid']:04X} (Status={d['status']}, Service={cur_drv})，正在自动装配临时 libusb-win32...")
        try:
            install_libusb0_for_pid(SONY_VID, d["pid"], "Sony ILCE-7RM3A Service Mode (Temp libusb)")
        except Exception:
            # Let a later wait-loop iteration / _open_terminal retry the same
            # PID after a transient failure instead of blacklisting it forever.
            if seen_pids is not None:
                seen_pids.discard(d["pid"])
            raise
        return True
    return False


def pin_clean_baseline() -> dict:
    """Pin the pre-injection driver state before the manual Zadig bind.

    ``restore_all_sony_drivers`` only removes packages that appear after this
    ownership baseline.  The baseline must therefore be captured while the
    camera is still on native ``USBSTOR`` and no Sony libusb package exists;
    otherwise the manual Zadig package could not be proven ours and would not
    be removed at the end.
    """
    infos = find_sony_libusb_infs()
    if infos:
        names = ", ".join(str(i.get("published_name") or "?") for i in infos)
        raise RuntimeError(
            "系统中已存在 Sony libusb 驱动包（" + names + "）。\n"
            "请先运行 .\\test.ps1 -Restore 恢复原生 USBSTOR 驱动，再重新运行一键注入。"
        )
    present = [d for d in list_sony_pnp_devices() if d["present"]]
    if present:
        msc = [
            d for d in present
            if d["pid"] == A7R3A_MSC_PID
            and d["service_lower"] == "usbstor"
            and d.get("status_upper", str(d["status"]).upper()) == "OK"
        ]
        if not msc:
            desc = ", ".join(
                f"0x{d['pid']:04X}({d['service'] or '无驱动'}/Status={d['status']})"
                for d in present
            )
            raise RuntimeError(
                "相机当前不是原生 USBSTOR 大容量存储状态（" + desc + "）。\n"
                "请先拔插/切回大容量存储并运行 .\\test.ps1 -Restore，确认原生驱动后再试。"
            )
    return _ensure_driver_backup()


def check_manual_binding(timeout: float = 20.0) -> tuple[bool, str]:
    """Read-only check of the user's manual Zadig binding.

    Requires 0x054C:0x0D99 to be present as libusb0/Status=OK and verifies
    with a fresh-process libusb open that the driver is actually usable.
    Never installs, removes, or binds any driver.
    """
    deadline = time.time() + timeout
    last = "未检测到 0x054C:0x0D99（大容量存储模式）"
    while True:
        present = [d for d in list_sony_pnp_devices() if d["present"]]
        msc = [d for d in present if d["pid"] == A7R3A_MSC_PID]
        if msc:
            d = msc[0]
            status_up = d.get("status_upper", str(d["status"]).upper())
            if d["service_lower"] == "libusb0" and status_up == "OK":
                remaining = max(1.0, deadline - time.time())
                ok, why = probe_libusb_device_fresh(
                    A7R3A_MSC_PID, timeout=min(15.0, remaining)
                )
                if ok:
                    return True, f"0x054C:0x0D99 libusb0 ({why})"
                last = f"libusb 打不开设备: {why}"
            else:
                last = (
                    f"当前驱动 {d['service'] or '无驱动'} "
                    f"(Status={d['status']})，不是 libusb0/OK"
                )
        else:
            last = "未检测到 0x054C:0x0D99（大容量存储模式）"
        if time.time() >= deadline:
            return False, last
        time.sleep(1.0)


def restore_all_sony_drivers(verbose: bool = True) -> dict:
    """Remove only Sony libusb packages installed after this tool's baseline.

    Unrelated Sony devices and packages that existed before the baseline are
    left untouched.  Without a readable baseline, no package is deleted.
    """
    if not is_windows():
        return {"removed": [], "remaining": [], "errors": []}
    require_admin("还原相机原生 USB 驱动")

    all_infs = find_sony_libusb_infs()
    backup = load_backup()
    baseline = _backup_baseline_names(backup)
    if baseline is None:
        if not all_infs:
            # Nothing that looks like a Sony libusb package exists, so there
            # is provably nothing to remove even though the baseline is
            # missing/corrupt.  Drop the unusable baseline file; do not claim
            # any package was removed.
            if verbose:
                print("[*] 未找到可用的所有权基线，但系统里也没有 Sony libusb 驱动包；无需还原。")
            clear_backup()
            return {"removed": [], "remaining": [], "errors": []}
        msg = (
            "没有找到本次工具安装驱动前的有效所有权基线 "
            f"({BACKUP_FILE})；为避免误删其它 Sony 设备的驱动，拒绝自动卸载。"
            "如确认相机仍由本工具旧版本占用，请手动在设备管理器中恢复。"
        )
        if verbose:
            print(f"[!] {msg}", file=sys.stderr)
        return {"removed": [], "remaining": list(all_infs), "errors": [msg]}
    infs = driver_packages_to_restore(all_infs, backup)
    removed: list[dict] = []
    errors: list[str] = []

    if infs and verbose:
        print(f"[*] 正在卸载 {len(infs)} 个 Sony 临时 libusb-win32 驱动包并恢复原生驱动...")

    for info in infs:
        pub = info["published_name"]
        pids_str = ",".join(f"0x{p:04X}" for p in info["pids"])
        res = subprocess.run(
            ["pnputil", "/delete-driver", pub, "/uninstall", "/force"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=60,
            **_HIDDEN_SUBPROCESS_KW,
        )
        if res.returncode in (0, 3010):
            removed.append(info)
            if verbose:
                print(f"[+] 已卸载临时驱动 {pub} (PID={pids_str})")
        else:
            msg = f"{pub} (PID={pids_str}) 卸载失败 exit={res.returncode}: {(res.stdout + res.stderr).strip()}"
            errors.append(msg)
            if verbose:
                print(f"[!] {msg}", file=sys.stderr)

    # Trigger PnP rescan so connected MSC devices immediately re-bind to USBSTOR.
    subprocess.run(
        ["pnputil", "/scan-devices"],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=60,
        **_HIDDEN_SUBPROCESS_KW,
    )
    time.sleep(1.0)

    remaining = driver_packages_to_restore(find_sony_libusb_infs(), backup)
    if not remaining and not errors:
        clear_backup()
        if verbose:
            print(f"[+] 已清除了本工具安装的 {len(removed)} 个驱动包；未触碰原有驱动包。")
    return {"removed": removed, "remaining": remaining, "errors": errors}


class SonyDriverGuard:
    """Context manager that temporarily binds libusb-win32 and restores all Sony drivers on exit."""

    def __init__(self, auto_restore: bool = True):
        self.auto_restore = auto_restore
        self.active = False

    def __enter__(self):
        if not is_windows():
            return self
        require_admin("一键自动驱动管理")
        state = snapshot_driver_state()
        save_backup(state)
        self.active = True
        try:
            ensure_camera_driver_for_entry()
        except Exception:
            if not find_sony_libusb_infs():
                clear_backup()
            raise
        return self

    def __exit__(self, exc_type, exc, tb):
        if not self.active or not self.auto_restore or not is_windows():
            return False
        try:
            res = restore_all_sony_drivers(verbose=True)
            if res["errors"] or res["remaining"]:
                print(
                    "[!] 提示：部分临时驱动未完全移除，请稍后运行 `.\\test.ps1 -Restore`。",
                    file=sys.stderr,
                )
        except Exception as restore_exc:
            print(f"[!] 自动还原驱动时出错: {restore_exc}", file=sys.stderr)
        return False


def format_status_lines() -> list[str]:
    if not is_windows():
        return ["非 Windows 系统，无需 libusb-win32 驱动替换/还原。"]
    lines: list[str] = []
    devs = list_sony_pnp_devices()
    present = [d for d in devs if d["present"]]
    infs = find_sony_libusb_infs()
    if present:
        for d in present:
            lines.append(
                f"当前连接: 0x054C:0x{d['pid']:04X} | Status={d['status']} | Class={d['class_name'] or '(none)'} | Service={d['service'] or '(none)'} | {d['friendly_name']}"
            )
    else:
        lines.append("当前连接: 未检测到在线的 Sony (0x054C) USB 设备")
    if infs:
        for info, ver in _sony_inf_driver_versions():
            pids_str = ",".join(f"0x{p:04X}" for p in info["pids"])
            lines.append(
                f"已安装 libusb-win32 驱动包: {info['published_name']} "
                f"(PID={pids_str}, v{ver or '?'}, {info['device_name'] or info['provider']})"
            )
    else:
        lines.append("已安装 libusb-win32 驱动包: 无 (系统处于干净原生驱动状态)")
    return lines


def main() -> int:
    ap = argparse.ArgumentParser(description="Sony A7R3A Windows USB driver manager")
    ap.add_argument("action",
                    choices=("status", "pin-baseline", "check-binding", "auto-bind",
                             "check-camera", "install-msc", "install-senser",
                             "restore", "zadig-path"))
    args = ap.parse_args()

    if args.action == "status":
        for line in format_status_lines():
            print(line)
        return 0
    if args.action == "pin-baseline":
        try:
            pin_clean_baseline()
        except (RuntimeError, OSError) as exc:
            print(str(exc), file=sys.stderr)
            return 2
        print(f"OK: clean driver baseline pinned ({BACKUP_FILE})")
        return 0
    if args.action == "check-binding":
        ok, why = check_manual_binding()
        if ok:
            print(f"OK: manual binding usable: {why}")
            return 0
        print(f"[X] manual binding not usable: {why}", file=sys.stderr)
        return 1
    if args.action == "zadig-path":
        print(ZADIG_EXE)
        print(f"present={ZADIG_EXE.is_file()} verified={verify_zadig_binary()}")
        return 0 if verify_zadig_binary() else 1
    if args.action in ("auto-bind", "check-camera", "install-msc"):
        try:
            info = ensure_camera_driver_for_entry()
        except (RuntimeError, FileNotFoundError, PermissionError) as exc:
            print(str(exc), file=sys.stderr)
            return 2
        print(f"OK: {info}")
        return 0
    if args.action == "install-senser":
        present = [d for d in list_sony_pnp_devices() if d["present"] and d["pid"] in SENSER_PIDS]
        pid = present[0]["pid"] if present else SENSER_PIDS[0]
        install_libusb0_for_pid(SONY_VID, pid, "Sony ILCE-7RM3A Service Mode (Temp libusb)")
        return 0
    if args.action == "restore":
        res = restore_all_sony_drivers(verbose=True)
        return 0 if not res["errors"] and not res["remaining"] else 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
