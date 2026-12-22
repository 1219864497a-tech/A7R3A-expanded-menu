"""Fail-closed camera identity checks shared by the injector and unit tests.

The authoritative model source available before patching is the camera's own
Mass-Storage extension command ``getCameraInfo()``.  Note that in the
vendored PMCA the device classes do not expose that method directly: it lives
on the ``SonyExtCmdCamera(dev)`` extension-command wrapper, which any
SonyExtCmdDevice (MSC or MTP) can drive through ``sendSonyExtCommand``.
Windows' PnP friendly name is only a hint: a temporary libusb INF controls
that string, and the old online check targeted a method that did not exist.
"""

from __future__ import annotations

import re


SUPPORTED_MODEL = "ILCE-7RM3A"
SUPPORTED_FIRMWARE_BUILD = "37161_01.2021032401"

# Accept the spellings Sony tools use, but require the trailing A and a token
# boundary.  In particular "ILCE-7RM3" must not match as a prefix.
_A7R3A_MODEL_RE = re.compile(r"(?<![A-Z0-9])ILCE[-_ ]?7RM3A(?![A-Z0-9])", re.IGNORECASE)


class CameraIdentityError(RuntimeError):
    """The connected camera cannot be proven to be the supported body."""


def _model_text(value: object) -> str:
    """Normalize str/bytes CameraInfo fields (firmware pads names with NULs)."""
    if isinstance(value, (bytes, bytearray, memoryview)):
        text = bytes(value).decode("utf-8", "replace")
    else:
        text = str(value or "")
    return text.replace("\x00", "").strip()


def is_supported_model(value: object) -> bool:
    return bool(_A7R3A_MODEL_RE.search(_model_text(value)))


def validate_camera_model(model: object, force: bool = False) -> str:
    """Return the canonical model or raise.

    ``force`` is deliberately explicit and must be reserved for a developer
    who has independently verified the body and firmware.
    """
    text = _model_text(model)
    if force:
        return text or "(forced)"
    if not text:
        raise CameraIdentityError(
            "无法从相机读取型号，拒绝注入。请让相机处于大容量存储模式后重试；"
            "不要用 --force 绕过未确认的机型。"
        )
    if not is_supported_model(text):
        raise CameraIdentityError(
            f"机型校验失败: {text!r} 不是受支持的 {SUPPORTED_MODEL}。"
            f"本工具只对 {SUPPORTED_MODEL} fw1.00 / build {SUPPORTED_FIRMWARE_BUILD} 的偏移负责。"
        )
    return SUPPORTED_MODEL


def _ext_cmd_camera(dev: object) -> object | None:
    """Return PMCA's extension-command wrapper for ``dev`` when available."""
    # Only devices that implement the Sony extension-command transport can
    # drive SonyExtCmdCamera.  In particular a Senser (Service Mode) node has
    # no such transport and must be reported as "no identity query" rather
    # than as a protocol error.
    if not callable(getattr(dev, "sendSonyExtCommand", None)):
        return None
    try:
        from pmca.usb.sony import SonyExtCmdCamera
    except Exception:
        return None
    try:
        return SonyExtCmdCamera(dev)
    except Exception:
        return None


def query_camera_model(dev: object) -> str:
    """Read the model over the camera's own extension protocol.

    Returns an empty string when this device object exposes no identity query;
    callers must treat that as an unverified camera (not as success).
    """
    getter = getattr(dev, "getCameraInfo", None)
    if not callable(getter):
        # SonyMscExtCmdDevice (vendored PMCA) does NOT define getCameraInfo;
        # the command is a method of the SonyExtCmdCamera wrapper.  Without
        # this fallback the gate could never pass on real hardware.
        wrapper = _ext_cmd_camera(dev)
        getter = getattr(wrapper, "getCameraInfo", None) if wrapper is not None else None
    if not callable(getter):
        return ""
    try:
        info = getter()
    except Exception as exc:  # protocol failure must not become a pass
        raise CameraIdentityError(f"读取相机 CameraInfo 失败: {exc}") from exc
    if isinstance(info, dict):
        model = info.get("modelName")
        if not model:
            model = info.get("model", "")
    else:
        model = getattr(info, "modelName", None)
        if not model:
            model = getattr(info, "model", "")
    return _model_text(model)
