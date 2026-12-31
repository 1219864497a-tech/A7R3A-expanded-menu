from __future__ import annotations

import ast
import contextlib
import io
import json
import subprocess
import sys
import types
import unittest
from collections import namedtuple
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "host"))
sys.path.insert(0, str(ROOT / "tools"))

import addon_log  # noqa: E402
import camera_identity as ci  # noqa: E402
import deploy_ram as dr  # noqa: E402
import kmod_load  # noqa: E402
import r3a_inject as inj  # noqa: E402
import win_usb_driver as wud  # noqa: E402


class CameraIdentityTests(unittest.TestCase):
    def test_exact_a7r3a_spellings_only(self):
        for value in (
            "ILCE-7RM3A",
            "ILCE7RM3A",
            "Sony ILCE-7RM3A Mass Storage",
            "ilce-7rm3a",
        ):
            with self.subTest(value=value):
                self.assertTrue(ci.is_supported_model(value))

    def test_plain_a7r3_and_unknown_do_not_match(self):
        for value in (
            "",
            None,
            "ILCE-7RM3",
            "ILCE7RM3",
            "ILCE-7RM3A2",
            "A7M3",
            "not-a-camera",
        ):
            with self.subTest(value=value):
                self.assertFalse(ci.is_supported_model(value))

    def test_validate_fails_closed(self):
        self.assertEqual(ci.validate_camera_model("ILCE-7RM3A"), "ILCE-7RM3A")
        for value in ("", None, "ILCE-7RM3"):
            with self.assertRaises(ci.CameraIdentityError):
                ci.validate_camera_model(value)
        self.assertEqual(ci.validate_camera_model("ILCE-7RM3", force=True), "ILCE-7RM3")

    def test_query_uses_camera_info_not_a_missing_get_model(self):
        class Camera:
            def getCameraInfo(self):
                return type("Info", (), {"modelName": "ILCE-7RM3A"})()

        self.assertEqual(ci.query_camera_model(Camera()), "ILCE-7RM3A")
        self.assertEqual(ci.query_camera_model(object()), "")

    def test_query_protocol_error_is_identity_error(self):
        class Camera:
            def getCameraInfo(self):
                raise OSError("usb gone")

        with self.assertRaises(ci.CameraIdentityError):
            ci.query_camera_model(Camera())

    def test_query_accepts_vendor_camera_info_formats(self):
        CameraInfo = namedtuple("CameraInfo", "plist modelName modelCode serial")

        class Camera:
            def __init__(self, info):
                self.info = info

            def getCameraInfo(self):
                return self.info

        cases = [
            CameraInfo(b"", "ILCE-7RM3A", "", ""),
            CameraInfo(b"", "ILCE-7RM3A\x00\x00", "", ""),
            {"modelName": "ILCE-7RM3A"},
            {"model": "ILCE-7RM3A"},
            {"modelName": b"ILCE-7RM3A"},
        ]
        for info in cases:
            with self.subTest(info=info):
                self.assertEqual(ci.query_camera_model(Camera(info)), "ILCE-7RM3A")
        self.assertEqual(ci.query_camera_model(Camera({"modelName": "", "model": "ILCE-7RM3"})), "ILCE-7RM3")
        self.assertFalse(ci.is_supported_model(b"ILCE-7RM3"))
        self.assertTrue(ci.is_supported_model(b"ILCE-7RM3A\x00"))

    def test_query_uses_ext_cmd_wrapper_for_vendor_devices_without_method(self):
        # Vendored SonyMscExtCmdDevice has no getCameraInfo attribute; the
        # command belongs to SonyExtCmdCamera(dev).  query_camera_model must
        # still be able to read CameraInfo on real hardware.
        class DeviceWithoutMethod:
            def sendSonyExtCommand(self, *args, **kwargs):
                raise AssertionError("mocked wrapper must not reach USB")

        class FakeWrapper:
            def __init__(self, dev):
                self.dev = dev

            def getCameraInfo(self):
                return {"modelName": "ILCE-7RM3A"}

        fake_sony = types.ModuleType("pmca.usb.sony")
        fake_sony.SonyExtCmdCamera = FakeWrapper
        with mock.patch.dict(sys.modules, {
            "pmca": types.ModuleType("pmca"),
            "pmca.usb": types.ModuleType("pmca.usb"),
            "pmca.usb.sony": fake_sony,
        }):
            self.assertEqual(ci.query_camera_model(DeviceWithoutMethod()), "ILCE-7RM3A")
        # With no pmca available at all and no method: unverified, not a pass.
        with mock.patch.object(ci, "_ext_cmd_camera", lambda dev: None):
            self.assertEqual(ci.query_camera_model(DeviceWithoutMethod()), "")


class AddonLogVerdictTests(unittest.TestCase):
    def verdict(self, lines: list[str]) -> tuple[int, str]:
        out = io.StringIO()
        old_stdin = sys.stdin
        try:
            sys.stdin = io.StringIO("\n".join(lines) + ("\n" if lines else ""))
            with contextlib.redirect_stdout(out):
                rc = addon_log.main(["-"])
        finally:
            sys.stdin = old_stdin
        return rc, out.getvalue()

    def test_unrelated_nonempty_log_is_not_pass(self):
        rc, text = self.verdict(["hello"])
        self.assertEqual(rc, 1)
        self.assertIn("VERDICT: WARN", text)
        self.assertNotIn("VERDICT: PASS", text)

    def test_empty_log_fails(self):
        rc, text = self.verdict([])
        self.assertEqual(rc, 2)
        self.assertIn("FAIL: empty log", text)

    def test_minimal_proven_full_install_passes(self):
        rc, text = self.verdict([
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x0",
            "SDK_PF_BAD=0x0",
            "SDK_INSTALL_MASK=0x7f",
            "SDK_TAB7_INSTALLED=0x1",
            "SDK_INSTALL_COMPLETE",
        ])
        self.assertEqual(rc, 0, text)
        self.assertIn("VERDICT: PASS", text)

    def test_aborted_partial_install_fails_even_with_alive(self):
        rc, text = self.verdict([
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x0",
            "SDK_PF_BAD=0x0",
            "SDK_INIT_ABORT=pb_focus",
            "SDK_INIT_ABORTED",
        ])
        self.assertEqual(rc, 2, text)
        self.assertIn("VERDICT: FAIL", text)

    def test_full_mask_without_tab7_proof_is_not_pass(self):
        rc, text = self.verdict([
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x0",
            "SDK_PF_BAD=0x0",
            "SDK_INSTALL_MASK=0x7f",
        ])
        self.assertEqual(rc, 2, text)

    def test_preflight_failure_fails(self):
        rc, text = self.verdict([
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x1",
            "SDK_PF_BAD=0x1",
            "SDK_PREFLIGHT_ABORT",
        ])
        self.assertEqual(rc, 2, text)

    def test_fault_after_complete_is_still_fatal(self):
        rc, text = self.verdict([
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x0",
            "SDK_PF_BAD=0x0",
            "SDK_INSTALL_MASK=0x7f",
            "SDK_TAB7_INSTALLED=0x1",
            "SDK_INSTALL_COMPLETE",
            "SDK_FAULT=0xb",
        ])
        self.assertEqual(rc, 2, text)
        self.assertIn("SDK_FAULT", text)

    def test_complete_without_terminal_marker_is_warn_not_pass(self):
        rc, text = self.verdict([
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x0",
            "SDK_PF_BAD=0x0",
            "SDK_INSTALL_MASK=0x7f",
            "SDK_TAB7_INSTALLED=0x1",
        ])
        self.assertEqual(rc, 1, text)
        self.assertIn("SDK_INSTALL_COMPLETE missing", text)

    def test_stuck_lut_install_is_fail_even_with_complete(self):
        rc, text = self.verdict([
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x0",
            "SDK_PF_BAD=0x0",
            "SDK_INSTALL_MASK=0x7f",
            "SDK_TAB7_INSTALLED=0x1",
            "SDK_NEW_LUT_BEFORE",
            "SDK_LUT_TRY=0x42004c",
            "SDK_INSTALL_COMPLETE",
        ])
        self.assertEqual(rc, 2, text)
        self.assertIn("SDK_NEW_LUT_AFTER missing", text)

    def test_clean_quit_and_partial_gate_are_not_admission_passes(self):
        base = [
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x0",
            "SDK_PF_BAD=0x0",
            "SDK_INSTALL_MASK=0x7f",
            "SDK_TAB7_INSTALLED=0x1",
            "SDK_INSTALL_COMPLETE",
            "SDK_QUIT_LIVE=0x0",
            "SDK_A7R3A_PORT_QUIT",
        ]
        rc, text = self.verdict(base)
        self.assertEqual(rc, 1, text)
        partial = [
            "SDK_A7R3A_PORT_ALIVE",
            "SDK_PREFLIGHT_BAD=0x0",
            "SDK_PF_BAD=0x0",
            "SDK_INSTALL_MASK=0x3",
            "SDK_INSTALL_COMPLETE",
        ]
        rc, text = self.verdict(partial)
        self.assertEqual(rc, 1, text)

    def test_legacy_utf16_and_current_utf8_logs_decode(self):
        text = "SDK_A7R3A_PORT_ALIVE\r\nSDK_PREFLIGHT_BAD=0x0\r\n"
        self.assertEqual(addon_log.decode_log_bytes(text.encode("utf-16")), text)
        self.assertEqual(addon_log.decode_log_bytes(text.encode("utf-8")), text)
        self.assertEqual(addon_log.decode_log_bytes(b"\xef\xbb\xbf" + text.encode("utf-8")), text)


class DriverOwnershipTests(unittest.TestCase):
    def test_only_tool_installed_packages_are_restored(self):
        baseline = {
            "libusb_infs": [
                {"published_name": "oem10.inf", "device_name": "unrelated Sony"},
            ]
        }
        current = [
            {"published_name": "oem10.inf"},
            {"published_name": "oem42.inf"},
            {"published_name": "OEM43.INF"},
        ]
        selected = wud.driver_packages_to_restore(current, baseline)
        self.assertEqual([x["published_name"] for x in selected], ["oem42.inf", "OEM43.INF"])

    def test_missing_backup_never_deletes_anything(self):
        current = [{"published_name": "oem42.inf"}]
        for backup in (None, {}, {"libusb_infs": "bad"}):
            self.assertEqual(wud.driver_packages_to_restore(current, backup), [])

    def test_bundled_admin_binaries_match_pinned_hashes(self):
        wud.verify_libusb1273_package()
        self.assertTrue(wud.verify_zadig_binary())
        wud.verify_bundled_binary(wud.WDI_SIMPLE_EXE, wud.WDI_SIMPLE_SHA256, "wdi-simple.exe")

    def test_tampered_hash_is_rejected(self):
        with self.assertRaises(RuntimeError):
            wud.verify_bundled_binary(wud.ZADIG_EXE, "0" * 64, "zadig")

    def test_fresh_libusb_probe_uses_a_new_python_process(self):
        # After pnputil binds the driver, the first open in the installing
        # process can fail with Access denied and libusb caches that failure.
        # The final probe must therefore run in a fresh child process.
        with mock.patch.object(wud.subprocess, "run",
                               return_value=_Proc(0, "bus 2 / addr 45\n")) as run:
            ok, why = wud.probe_libusb_device_fresh(0x0D99)
        self.assertTrue(ok)
        self.assertEqual(why, "bus 2 / addr 45")
        cmd = run.call_args[0][0]
        self.assertEqual(cmd[:3], [sys.executable, "-B", "-c"])
        self.assertIn("W.probe_libusb_device", cmd[3])
        self.assertEqual(cmd[4:], [str(wud.TOOLS_DIR), str(0x0D99)])
        self.assertEqual(run.call_args[1]["cwd"], str(wud.SDK_DIR))

    def test_fresh_libusb_probe_reports_child_failure(self):
        with mock.patch.object(wud.subprocess, "run",
                               return_value=_Proc(1, "Access denied")) as _run:
            ok, why = wud.probe_libusb_device_fresh(0x0D99)
        self.assertFalse(ok)
        self.assertEqual(why, "Access denied")

    def test_auto_bind_probes_with_fresh_process_not_stale_parent_context(self):
        import inspect
        source = inspect.getsource(wud.install_libusb_1273)
        self.assertIn("probe_libusb_device_fresh(pid)", source)
        self.assertNotIn("probe_libusb_device(pid)", source)
        self.assertIn("probe_deadline = time.time() + 30.0", source)

    def test_pin_clean_baseline_requires_native_usbstor_without_libusb(self):
        native = [{"present": True, "pid": 0x0D99, "service_lower": "usbstor",
                   "service": "USBSTOR", "status": "OK", "status_upper": "OK"}]
        with mock.patch.object(wud, "find_sony_libusb_infs",
                               return_value=[{"published_name": "oem95.inf"}]), \
             mock.patch.object(wud, "_ensure_driver_backup",
                               lambda: self.fail("must not pin over existing libusb")):
            with self.assertRaises(RuntimeError) as ctx:
                wud.pin_clean_baseline()
        self.assertIn("-Restore", str(ctx.exception))

        bound = [{"present": True, "pid": 0x0D99, "service_lower": "libusb0",
                  "service": "libusb0", "status": "OK", "status_upper": "OK"}]
        with mock.patch.object(wud, "find_sony_libusb_infs", return_value=[]), \
             mock.patch.object(wud, "list_sony_pnp_devices", return_value=bound), \
             mock.patch.object(wud, "_ensure_driver_backup",
                               lambda: self.fail("must not pin while libusb is bound")):
            with self.assertRaises(RuntimeError):
                wud.pin_clean_baseline()

        with mock.patch.object(wud, "find_sony_libusb_infs", return_value=[]), \
             mock.patch.object(wud, "list_sony_pnp_devices", return_value=native), \
             mock.patch.object(wud, "_ensure_driver_backup",
                               return_value={"libusb_infs": []}) as ensure:
            self.assertEqual(wud.pin_clean_baseline(), {"libusb_infs": []})
        ensure.assert_called_once_with()

    def test_check_manual_binding_is_read_only_and_requires_usable_libusb(self):
        libusb = {"present": True, "pid": 0x0D99, "service_lower": "libusb0",
                  "service": "libusb0", "status": "OK", "status_upper": "OK"}
        usbstor = dict(libusb, service_lower="usbstor", service="USBSTOR")
        with mock.patch.object(wud, "list_sony_pnp_devices", return_value=[libusb]), \
             mock.patch.object(wud, "probe_libusb_device_fresh",
                               return_value=(True, "bus 1 / addr 7")) as probe, \
             mock.patch.object(wud, "install_libusb_1273",
                               side_effect=AssertionError("check-binding must be read-only")), \
             mock.patch.object(wud, "restore_all_sony_drivers",
                               side_effect=AssertionError("check-binding must be read-only")):
            ok, why = wud.check_manual_binding(timeout=1.0)
        self.assertTrue(ok)
        self.assertIn("bus 1 / addr 7", why)
        probe.assert_called_once()

        with mock.patch.object(wud, "list_sony_pnp_devices", return_value=[usbstor]):
            ok, why = wud.check_manual_binding(timeout=0.0)
        self.assertFalse(ok)
        self.assertIn("libusb0", why)

        with mock.patch.object(wud, "list_sony_pnp_devices", return_value=[libusb]), \
             mock.patch.object(wud, "probe_libusb_device_fresh",
                               return_value=(False, "Access denied")):
            ok, why = wud.check_manual_binding(timeout=0.0)
        self.assertFalse(ok)
        self.assertIn("Access denied", why)


class HardenedBinaryGateTests(unittest.TestCase):
    def test_marker_gate_rejects_old_artifacts(self):
        # The checked-in dist is intentionally still the pre-hardening build;
        # the fixed host must refuse it until the camera modules are rebuilt
        # and accepted on hardware.
        with self.assertRaises(RuntimeError):
            dr.require_hardened_kernel_module((ROOT / "prebuilt" / "a7r3_fl4_r3a.ko").read_bytes())
        with self.assertRaises(RuntimeError):
            dr.validate_arm32_shared_elf(ROOT / "dist" / "addon_lut.so")

    def test_marker_gate_accepts_when_all_present(self):
        markers = (b"one", b"two")
        dr.require_binary_markers(b"xxone--twoxx", markers, "test")
        with self.assertRaises(RuntimeError):
            dr.require_binary_markers(b"xxonexx", markers, "test")


class _Clock:
    """Deterministic monotonic clock so polling loops never sleep for real."""

    def __init__(self, start: float = 1000.0):
        self.now = start
        self.slept: list[float] = []

    def monotonic(self) -> float:
        return self.now

    def sleep(self, seconds: float) -> None:
        self.slept.append(float(seconds))
        self.now += max(0.0, float(seconds))


class _FakeUsbDriver:
    def vendorRequestOut(self, *args, **kwargs):
        return None


class _FakeMsc:
    def __init__(self, model="ILCE-7RM3A"):
        self.driver = _FakeUsbDriver()
        self.model = model
        self.info_calls = 0

    def getCameraInfo(self):
        self.info_calls += 1
        if isinstance(self.model, Exception):
            raise self.model
        return {"modelName": self.model}


class _FakeSenser:
    def __init__(self):
        self.driver = _FakeUsbDriver()
        self.reads = 0

    def readTerminal(self):
        self.reads += 1
        return b""


class _FakeMtp:
    def __init__(self):
        self.driver = _FakeUsbDriver()


@contextlib.contextmanager
def _service_env(dev, senser_after=(), clock=None, shell_result="PING\n"):
    """Patch deploy_ram's USB/class globals so ensure_service_terminal is offline."""
    clock = clock or _Clock()
    events: list[str] = []

    class FakeAuth:
        def __init__(self, driver):
            self.driver = driver

        def start(self):
            events.append("auth.start")

        def authenticate(self):
            events.append("auth.authenticate")

    class FakeSenserCamera:
        def __init__(self, d):
            self.dev = d

        def setTerminalEnable(self, enabled):
            events.append(f"terminal.enable:{bool(enabled)}")

    with mock.patch.object(dr, "require_usb_runtime", lambda: None), \
        mock.patch.object(dr, "getDevice", lambda driver: dev), \
        mock.patch.object(dr, "SonyMtpExtCmdDevice", _FakeMtp), \
        mock.patch.object(dr, "SonyMscExtCmdDevice", _FakeMsc), \
        mock.patch.object(dr, "SonySenserDevice", _FakeSenser), \
        mock.patch.object(dr, "SonySenserAuthDevice", FakeAuth), \
        mock.patch.object(dr, "SonySenserCamera", FakeSenserCamera), \
        mock.patch.object(dr, "listDevices", lambda driver, quiet=False: list(senser_after)), \
        mock.patch.object(dr, "shell_command", lambda d, cmd, timeout=15: shell_result), \
        mock.patch.object(dr, "time", clock):
        yield events


class ServiceTerminalIdentityTests(unittest.TestCase):
    def test_wrong_model_msc_is_refused_before_any_usb_command(self):
        dev = _FakeMsc("ILCE-7RM3")
        with _service_env(dev, senser_after=[_FakeSenser()]) as events:
            with self.assertRaises(ci.CameraIdentityError):
                dr.ensure_service_terminal(object())
        self.assertEqual(events, [])
        self.assertEqual(dev.info_calls, 1)

    def test_force_is_the_only_way_past_a_wrong_model_msc(self):
        dev = _FakeMsc("ILCE-7RM3")
        senser = _FakeSenser()
        with _service_env(dev, senser_after=[senser]) as events:
            self.assertIs(dr.ensure_service_terminal(object(), force=True), senser)
        self.assertEqual(dev.info_calls, 0)
        self.assertIn("auth.start", events)

    def test_senser_is_refused_by_default(self):
        dev = _FakeSenser()
        with _service_env(dev) as events:
            with self.assertRaises(ci.CameraIdentityError):
                dr.ensure_service_terminal(object())
        self.assertEqual(events, [])
        self.assertEqual(dev.reads, 0)

    def test_senser_allowed_for_read_only_caller_or_session_proof(self):
        for kwargs in (
            {"require_model": False},
            {"require_model": True, "model_verified": True},
            {"require_model": False, "model_verified": True},
        ):
            with self.subTest(kwargs=kwargs):
                dev = _FakeSenser()
                with _service_env(dev) as events:
                    self.assertIs(dr.ensure_service_terminal(object(), **kwargs), dev)
                self.assertGreater(dev.reads, 0)
                self.assertEqual(events, [])

    def test_mtp_is_refused_before_identity_query(self):
        with _service_env(_FakeMtp()) as events:
            with self.assertRaises(RuntimeError) as cm:
                dr.ensure_service_terminal(object())
        self.assertNotIsInstance(cm.exception, ci.CameraIdentityError)
        self.assertIn("MTP", str(cm.exception))
        self.assertEqual(events, [])

    def test_msc_correct_model_then_service_switch(self):
        msc = _FakeMsc("ILCE-7RM3A")
        senser = _FakeSenser()
        with _service_env(msc, senser_after=[senser]) as events:
            self.assertIs(dr.ensure_service_terminal(object()), senser)
        self.assertEqual(msc.info_calls, 1)
        self.assertEqual(
            events,
            ["auth.start", "auth.authenticate", "auth.start", "auth.authenticate", "terminal.enable:True"],
        )

    def test_session_proof_does_not_waive_available_msc_query(self):
        dev = _FakeMsc("ILCE-7RM3")
        with _service_env(dev, senser_after=[_FakeSenser()]) as events:
            with self.assertRaises(ci.CameraIdentityError):
                dr.ensure_service_terminal(object(), require_model=False, model_verified=True)
        self.assertEqual(dev.info_calls, 1)
        self.assertEqual(events, [])

        good = _FakeMsc("ILCE-7RM3A")
        senser = _FakeSenser()
        with _service_env(good, senser_after=[senser]) as events:
            self.assertIs(
                dr.ensure_service_terminal(object(), require_model=False, model_verified=True), senser
            )
        self.assertEqual(good.info_calls, 1)

    def test_msc_node_can_skip_query_only_for_read_only_caller(self):
        dev = _FakeMsc("not-a-camera")
        senser = _FakeSenser()
        with _service_env(dev, senser_after=[senser]) as events:
            self.assertIs(dr.ensure_service_terminal(object(), require_model=False), senser)
        self.assertEqual(dev.info_calls, 0)

    def test_query_exception_is_identity_error(self):
        dev = _FakeMsc(OSError("usb gone"))
        with _service_env(dev) as events:
            with self.assertRaises(ci.CameraIdentityError):
                dr.ensure_service_terminal(object())
        self.assertEqual(events, [])


class _FakeUsbCtx:
    def __enter__(self):
        return object()

    def __exit__(self, *exc):
        return False


_TEST_OFFSETS = {"svc": 0x00024F78, "dlopen": 0x00000BB1, "dlerror": 0x00000DED}


class InjectorFlowTests(unittest.TestCase):
    def test_open_terminal_forwards_model_flags_on_every_retry(self):
        calls = []
        waits = []

        class D:
            @staticmethod
            def ensure_service_terminal(driver, force=False, on_wait_senser=None,
                                        require_model=True, model_verified=False):
                calls.append((force, require_model, model_verified))
                if len(calls) < 3:
                    raise RuntimeError("No Sony device found\nUSB 诊断: fake")
                return "DEV"

        with mock.patch.object(inj, "time", _Clock()):
            dev = inj._open_terminal(
                D, object(), False, lambda: waits.append(1) or True,
                require_model=True, model_verified=True,
            )
        self.assertEqual(dev, "DEV")
        self.assertEqual(calls, [(False, True, True)] * 3)
        self.assertEqual(len(waits), 2)

    def test_open_terminal_does_not_retry_identity_failure(self):
        calls = []

        class D:
            @staticmethod
            def ensure_service_terminal(driver, force=False, on_wait_senser=None,
                                        require_model=True, model_verified=False):
                calls.append((force, require_model, model_verified))
                raise ci.CameraIdentityError("机型校验失败")

        with mock.patch.object(inj, "time", _Clock()):
            with self.assertRaises(ci.CameraIdentityError):
                inj._open_terminal(D, object(), False, lambda: True, require_model=True)
        self.assertEqual(calls, [(False, True, False)])

    def _run_main(self, args, open_rec, shell=None):
        """
        Run r3a_inject.main() with deploy_ram fully faked (no USB access).
        ``open_rec`` receives one (force, require_model, model_verified) tuple
        per _open_terminal call.
        """
        def fake_open(D, driver, force, on_wait, require_model=True, model_verified=False):
            open_rec.append((force, require_model, model_verified))
            return object()

        patches = [
            mock.patch.object(sys, "argv", ["r3a_inject.py"] + args),
            mock.patch.object(inj, "resolve", lambda: dict(_TEST_OFFSETS)),
            mock.patch.object(inj, "_senser_wait_callback", lambda: None),
            mock.patch.object(inj, "_open_terminal", fake_open),
            mock.patch.object(dr, "open_usb_drivers", lambda: _FakeUsbCtx()),
            mock.patch.object(dr, "validate_arm32_shared_elf", lambda p: b"elf"),
            mock.patch.object(dr, "require_hardened_kernel_module", lambda data: None),
            mock.patch.object(dr, "require_hardened_probe_module", lambda data: None),
            mock.patch.object(dr, "upload_tmpbt", lambda *a, **k: None),
            mock.patch.object(dr, "SenserPlatformBackend", lambda cam: object()),
            mock.patch.object(dr, "SonySenserCamera", lambda dev: object()),
            mock.patch.object(dr, "cmd_deploy", lambda backend, sh, so, open_now, force=False: 0),
            mock.patch.object(dr, "shell_command", shell or (lambda dev, cmd, timeout=15: "")),
        ]
        out = io.StringIO()
        with contextlib.ExitStack() as stack:
            for p in patches:
                stack.enter_context(p)
            with contextlib.redirect_stdout(out):
                rc = inj.main()
        return rc, out.getvalue()

    def test_so_step_forwards_model_verified_session_proof(self):
        # An existing repo file stands in for the .so (ELF validation is faked).
        so = ROOT / "host" / "camera_identity.py"
        for extra, expected in (
            ([], (False, True, False)),
            (["--model-verified"], (False, True, True)),
            (["--force"], (True, True, False)),
        ):
            with self.subTest(extra=extra):
                rec = []
                rc, _ = self._run_main(["--so", str(so)] + extra, rec)
                self.assertEqual(rc, 0)
                self.assertEqual(rec, [expected])

    def test_status_path_uses_read_only_terminal_without_model_gate(self):
        rec = []
        rc, _ = self._run_main(["--status"], rec, shell=lambda dev, cmd, timeout=15: "")
        self.assertEqual(rc, 0)
        self.assertEqual(rec, [(False, False, False)])

    def test_kmod_step_keeps_model_gate_enabled(self):
        # Any existing file with a safe module name works; the marker gate and
        # upload are faked by _run_main.
        ko = ROOT / "host" / "kmod_load.py"
        rec = []
        def shell(dev, cmd, timeout=15):
            if "dmesg" in cmd:
                return "a7r3_fl4: installed 5/5 hooks, write hook via probe_kernel_write\n"
            return "RC_0\n"
        rc, text = self._run_main(["--kmod", str(ko)], rec, shell=shell)
        self.assertEqual(rc, 0)
        self.assertIn("FL4_READY_5_OF_5", text)
        self.assertEqual(rec, [(False, True, False)])

    def test_kmod_rc0_without_five_of_five_ack_is_nonzero(self):
        ko = ROOT / "host" / "kmod_load.py"
        rec = []
        rc, text = self._run_main(
            ["--kmod", str(ko)], rec,
            shell=lambda dev, cmd, timeout=15: "RC_0\n" if "insmod" in cmd else "kept loaded, no hook count\n",
        )
        self.assertEqual(rc, 6, text)
        self.assertIn("没有五个钩子的完整安装确认", text)
        self.assertNotRegex(text, r"installed\s+\d+/\d+\s+hooks")
        self.assertNotIn("FL4_READY_5_OF_5", text)

    def test_kmod_returns_nonzero_when_rc_is_not_success(self):
        ko = ROOT / "host" / "kmod_load.py"
        rec = []
        rc, _ = self._run_main(["--kmod", str(ko)], rec, shell=lambda dev, cmd, timeout=15: "insmod: busy\nRC_1\n")
        self.assertEqual(rc, 5)

    def test_kmod_rejects_unsafe_filename_before_opening_usb(self):
        data = b"xx" + dr.HARDENED_KMOD_MARKERS[0] + dr.HARDENED_KMOD_MARKERS[1] + b"yy"
        for name in ("evil;id.ko", "-rf.ko", "a b.ko"):
            with self.subTest(name=name):
                rec = []
                # The file's existence is faked so the test reaches the name
                # validation (the sandbox used for this test suite cannot
                # create files with these names).
                with mock.patch.object(Path, "is_file", lambda self: True), \
                     mock.patch.object(Path, "read_bytes", lambda self: data):
                    with self.assertRaises(SystemExit):
                        self._run_main([f"--kmod={name}"], rec)
                self.assertEqual(rec, [])

    def test_probe_kmod_requires_five_of_five_read_only_report(self):
        ko = ROOT / "host" / "kmod_load.py"

        def shell(dev, cmd, timeout=15):
            if "insmod" in cmd:
                return "insmod: can't insert probe: Invalid argument\nRC_255\n"
            if "dmesg" in cmd:
                return (
                    "a7r3_fl4: A7R3A_FL4_PROBE_READ_ONLY_HARDENED\n"
                    "a7r3_fl4: probe coord @63d8fbde MATCH\n"
                    "a7r3_fl4: probe done 5/5 matched, nothing written (dry run)\n"
                )
            return ""

        rec = []
        rc, text = self._run_main(["--probe-kmod", str(ko)], rec, shell=shell)
        self.assertEqual(rc, 0, text)
        self.assertIn("FL4_PROBE_5_OF_5_READ_ONLY", text)
        self.assertNotIn("FL4_READY_5_OF_5", text)
        # Probe is an injection-mode operation and must pass the camera gate.
        self.assertEqual(rec, [(False, True, False)])

        def shell_mismatch(dev, cmd, timeout=15):
            out = shell(dev, cmd, timeout)
            return out.replace("probe done 5/5", "probe done 4/5")

        rc, text = self._run_main(["--probe-kmod", str(ko)], [], shell=shell_mismatch)
        self.assertEqual(rc, 6, text)
        self.assertNotIn("FL4_PROBE_5_OF_5_READ_ONLY", text)

    def test_probe_and_real_kmod_are_mutually_exclusive(self):
        ko = ROOT / "host" / "kmod_load.py"
        with self.assertRaises(SystemExit):
            self._run_main(["--kmod", str(ko), "--probe-kmod", str(ko)], [])


class _QuitShell:
    """Fake camera shell for the ``--quit`` acknowledgement protocol."""

    def __init__(self, ack=True, write_rc=0, leftover=()):
        self.ack = ack
        self.write_rc = write_rc
        self.leftover = list(leftover)
        self.commands: list[str] = []
        self.cleaned = False

    def __call__(self, dev, cmd, timeout=15):
        self.commands.append(cmd)
        if cmd.startswith("rm -f /tmp_bt/addon_quit_done; : > /tmp_bt/addon_quit"):
            return f"QUIT_RC_{self.write_rc}\n"
        if "addon_quit_done" in cmd and "addon_live" in cmd and cmd.startswith("if [ -f"):
            if self.ack == "both":
                return "DONE\nLIVE\n"
            return "DONE\n" if self.ack else "LIVE\n"
        if cmd.startswith("for f in /tmp_bt/addon_*"):
            self.cleaned = True
            return "CLEAN_DONE\n"
        if cmd.startswith("/bin/busybox ls -1 /tmp_bt/addon_*"):
            if not self.cleaned:
                return "/tmp_bt/addon_live\n"
            return "/tmp_bt/addon.log\n" + "".join(name + "\n" for name in self.leftover)
        if cmd.startswith("/bin/busybox tail"):
            return "SDK_A7R3A_PORT_QUIT\n"
        if cmd.startswith("if [ -f /tmp_bt/addon.log ]"):
            return "LOG_OK\n"
        return ""

    def cleanup_commands(self):
        return [c for c in self.commands if c.startswith("for f in /tmp_bt/addon_*")]


class QuitFlowTests(unittest.TestCase):
    def _run_quit(self, shell):
        clock = _Clock()
        out = io.StringIO()
        with mock.patch.object(sys, "argv", ["r3a_inject.py", "--quit"]), \
             mock.patch.object(inj, "resolve", lambda: dict(_TEST_OFFSETS)), \
             mock.patch.object(inj, "_senser_wait_callback", lambda: None), \
             mock.patch.object(inj, "_open_terminal", lambda *a, **k: object()), \
             mock.patch.object(inj, "time", clock), \
             mock.patch.object(dr, "open_usb_drivers", lambda: _FakeUsbCtx()), \
             mock.patch.object(dr, "shell_command", shell), \
             contextlib.redirect_stdout(out):
            rc = inj.main()
        return rc, out.getvalue(), clock

    def test_confirmed_quit_cleans_controls_but_not_addon_log(self):
        shell = _QuitShell(ack=True)
        rc, text, _clock = self._run_quit(shell)
        self.assertEqual(rc, 0)
        self.assertTrue(shell.cleaned)
        self.assertIn("已逐项撤销", text)
        cleanup = shell.cleanup_commands()
        self.assertEqual(len(cleanup), 1)
        # addon.log is preserved by the shell loop, not wiped by a bare glob.
        self.assertIn("/tmp_bt/addon.log)", cleanup[0])
        self.assertIn('rm -f "$f"', cleanup[0])
        self.assertNotIn("rm -f /tmp_bt/addon_*;", cleanup[0])

    def test_unacknowledged_quit_keeps_live_marker_and_never_cleans(self):
        shell = _QuitShell(ack=False)
        rc, text, clock = self._run_quit(shell)
        self.assertEqual(rc, 3)
        self.assertFalse(shell.cleaned)
        self.assertEqual(shell.cleanup_commands(), [])
        self.assertFalse(any("ls -1 /tmp_bt/addon_*" in c for c in shell.commands))
        self.assertIn("保留 addon_live", text)
        # Poll loop is bounded by ~6 s, not open-ended.
        self.assertGreaterEqual(sum(clock.slept), 6.0)
        self.assertLessEqual(sum(clock.slept), 7.5)

    def test_quit_done_with_live_marker_still_present_is_not_acknowledged(self):
        shell = _QuitShell(ack="both")
        rc, _text, _clock = self._run_quit(shell)
        self.assertEqual(rc, 3)
        self.assertFalse(shell.cleaned)

    def test_failed_write_of_quit_marker_returns_3_without_polling(self):
        shell = _QuitShell(ack=True, write_rc=1)
        rc, _text, _clock = self._run_quit(shell)
        self.assertEqual(rc, 3)
        self.assertFalse(shell.cleaned)
        self.assertEqual(len(shell.commands), 1)

    def test_cleanup_leftover_is_reported_as_failure(self):
        shell = _QuitShell(ack=True, leftover=["/tmp_bt/addon_live"])
        rc, text, _clock = self._run_quit(shell)
        self.assertEqual(rc, 4)
        self.assertTrue(shell.cleaned)
        self.assertIn("未清理干净", text)


class ShellSafetyTests(unittest.TestCase):
    def test_trailing_status_parser_requires_final_token(self):
        self.assertEqual(dr.parse_trailing_rc("insmod ok\nRC_0\n"), 0)
        self.assertEqual(dr.parse_trailing_rc("insmod: /tmp_bt/RC_0.ko: File exists\nRC_1\n"), 1)
        self.assertIsNone(dr.parse_trailing_rc("insmod: /tmp_bt/RC_0.ko: File exists"))
        self.assertIsNone(dr.parse_trailing_rc("RC_0 trailing"))
        self.assertIsNone(dr.parse_trailing_rc(None))
        self.assertEqual(dr.parse_trailing_rc("blah\nQUIT_RC_0\n", "QUIT_RC_"), 0)

    def test_kmod_names_reject_shell_metacharacters(self):
        self.assertEqual(dr.validate_kmod_module_name("a7r3_fl4_r3a"), "a7r3_fl4_r3a")
        for bad in ("", "-rf", "a;b", "a b", "a/b", "a$(id)", "a.b", "..", "a\nb"):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    dr.validate_kmod_module_name(bad)

    def test_gate_names_reject_shell_metacharacters(self):
        self.assertEqual(dr.gate_path_for_name("addon_lut"), "/tmp_bt/addon_lut")
        self.assertEqual(dr.gate_path_for_name("pb_focus"), "/tmp_bt/addon_pb_focus")
        self.assertEqual(dr.gate_path_for_name(" dry "), "/tmp_bt/addon_dry")
        for bad in ("evil;rm", "x$(id)", "a b", "../x", "a/b", "addon_", ""):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    dr.gate_path_for_name(bad)

    def test_kmod_load_cli_rejects_unsafe_name_before_usb(self):
        with mock.patch.object(sys, "argv", ["kmod_load.py", "evil;id.ko"]), \
             mock.patch.object(dr, "require_usb_runtime", lambda: self.fail("must not touch USB")):
            self.assertEqual(kmod_load.main(), 2)
        with mock.patch.object(sys, "argv", ["kmod_load.py"]):
            self.assertEqual(kmod_load.main(), 2)


class _Proc:
    def __init__(self, rc=0, out=""):
        self.returncode = rc
        self.stdout = out
        self.stderr = ""


class DriverBackupSafetyTests(unittest.TestCase):
    """Ownership/backup logic, exercised entirely in memory.

    The test sandbox may deny file writes from Python, so BACKUP_FILE is a
    mock (with a mocked atomic replace) rather than a temporary file.
    """

    def _backup_mock(self, text=None):
        target = mock.MagicMock()
        target.exists.return_value = text is not None
        target.is_file.return_value = text is not None
        if text is None:
            target.read_text.side_effect = FileNotFoundError("missing")
        else:
            target.read_text.return_value = text
        return target

    def test_save_backup_never_overwrites_existing_baseline_unless_asked(self):
        existing = self._backup_mock('{"libusb_infs": [], "tag": "first"}')
        with mock.patch.object(wud, "BACKUP_FILE", existing):
            self.assertIs(wud.save_backup({"tag": "second"}), existing)
        existing.write_text.assert_not_called()

        tmp = mock.MagicMock()
        tmp.exists.return_value = False
        existing.with_name.return_value = tmp
        with mock.patch.object(wud, "BACKUP_FILE", existing), \
             mock.patch.object(wud.os, "replace") as replace:
            self.assertIs(wud.save_backup({"tag": "third"}, overwrite=True), existing)
        written = json.loads(tmp.write_text.call_args.args[0])
        self.assertEqual(written, {"tag": "third"})
        replace.assert_called_once_with(tmp, existing)

    def test_save_backup_creates_new_baseline_atomically(self):
        missing = self._backup_mock(None)
        tmp = mock.MagicMock()
        tmp.exists.return_value = False
        missing.with_name.return_value = tmp
        with mock.patch.object(wud, "BACKUP_FILE", missing), \
             mock.patch.object(wud.os, "replace") as replace:
            self.assertIs(wud.save_backup({"libusb_infs": []}), missing)
        self.assertEqual(json.loads(tmp.write_text.call_args.args[0]), {"libusb_infs": []})
        replace.assert_called_once_with(tmp, missing)

    def test_load_backup_rejects_missing_corrupt_and_non_dict_data(self):
        with mock.patch.object(wud, "BACKUP_FILE", self._backup_mock('{"libusb_infs": []}')):
            self.assertEqual(wud.load_backup(), {"libusb_infs": []})
        for bad in ("{", "[]", '"x"', None):
            with self.subTest(bad=bad):
                with mock.patch.object(wud, "BACKUP_FILE", self._backup_mock(bad)):
                    self.assertIsNone(wud.load_backup())

    def test_ensure_backup_reuses_valid_and_refuses_corrupt_existing(self):
        valid = self._backup_mock('{"libusb_infs": [{"published_name": "oem1.inf"}]}')
        with mock.patch.object(wud, "BACKUP_FILE", valid), \
             mock.patch.object(wud, "snapshot_driver_state", lambda: self.fail("must not re-snapshot")):
            self.assertEqual(wud._ensure_driver_backup(),
                             {"libusb_infs": [{"published_name": "oem1.inf"}]})
        valid.write_text.assert_not_called()

        for bad in ('{"libusb_infs": [', '{"devices": []}', "[]"):
            with self.subTest(bad=bad):
                target = self._backup_mock(bad)
                with mock.patch.object(wud, "BACKUP_FILE", target), \
                     mock.patch.object(wud, "snapshot_driver_state",
                                       lambda: self.fail("must not snapshot over an unusable baseline")):
                    with self.assertRaises(RuntimeError):
                        wud._ensure_driver_backup()
                target.write_text.assert_not_called()
                target.unlink.assert_not_called()

        missing = self._backup_mock(None)
        tmp = mock.MagicMock()
        tmp.exists.return_value = False
        missing.with_name.return_value = tmp
        with mock.patch.object(wud, "BACKUP_FILE", missing), \
             mock.patch.object(wud, "snapshot_driver_state", lambda: {"libusb_infs": []}), \
             mock.patch.object(wud.os, "replace") as replace:
            state = wud._ensure_driver_backup()
        self.assertEqual(state, {"libusb_infs": []})
        self.assertEqual(json.loads(tmp.write_text.call_args.args[0]), {"libusb_infs": []})
        replace.assert_called_once_with(tmp, missing)

    def test_valid_empty_baseline_marks_all_current_packages_owned(self):
        current = [{"published_name": "oem42.inf"}, {"published_name": "oem10.inf"}]
        selected = wud.driver_packages_to_restore(current, {"libusb_infs": []})
        self.assertEqual([x["published_name"] for x in selected], ["oem42.inf", "oem10.inf"])

    def test_entries_without_published_name_are_never_selected(self):
        self.assertEqual(
            wud.driver_packages_to_restore([{"published_name": ""}, {}, "bad"], {"libusb_infs": []}),
            [],
        )

    def _run_restore(self, backup, current, delete_rc=0):
        calls = []

        def fake_run(cmd, **kwargs):
            calls.append(list(cmd))
            if cmd[:2] == ["pnputil", "/delete-driver"]:
                if delete_rc == 0:
                    current[:] = [i for i in current if i["published_name"] != cmd[2]]
                return _Proc(delete_rc, "" if delete_rc == 0 else "access denied")
            return _Proc(0)

        with mock.patch.object(wud, "BACKUP_FILE", mock.MagicMock()), \
             mock.patch.object(wud, "load_backup", lambda: backup), \
             mock.patch.object(wud, "clear_backup") as clear, \
             mock.patch.object(wud, "find_sony_libusb_infs", lambda pids=None: list(current)), \
             mock.patch.object(wud.subprocess, "run", side_effect=fake_run), \
             mock.patch.object(wud.time, "sleep", lambda s: None), \
             mock.patch.object(wud, "require_admin", lambda *a, **k: None), \
             mock.patch.object(wud, "is_windows", lambda: True):
            result = wud.restore_all_sony_drivers(verbose=False)
        return result, calls, clear

    def test_restore_removes_only_owned_packages_and_clears_backup(self):
        backup = {"libusb_infs": [{"published_name": "oem10.inf"}]}
        current = [
            {"published_name": "oem10.inf", "pids": [0x0D99]},
            {"published_name": "oem42.inf", "pids": [0x0D99]},
            {"published_name": "OEM43.INF", "pids": [0x0336]},
        ]
        result, calls, clear = self._run_restore(backup, current)
        self.assertEqual([x["published_name"] for x in result["removed"]], ["oem42.inf", "OEM43.INF"])
        self.assertEqual(result["remaining"], [])
        self.assertEqual(result["errors"], [])
        self.assertTrue(clear.called)
        delete_calls = [c for c in calls if c[:2] == ["pnputil", "/delete-driver"]]
        self.assertEqual([c[2] for c in delete_calls], ["oem42.inf", "OEM43.INF"])
        self.assertTrue(any(c == ["pnputil", "/scan-devices"] for c in calls))

    def test_restore_failure_is_reported_and_backup_kept(self):
        current = [{"published_name": "oem42.inf", "pids": [0x0D99]}]
        result, _calls, clear = self._run_restore({"libusb_infs": []}, current, delete_rc=5)
        self.assertEqual(result["removed"], [])
        self.assertEqual(len(result["errors"]), 1)
        self.assertEqual([x["published_name"] for x in result["remaining"]], ["oem42.inf"])
        self.assertFalse(clear.called)

    def test_restore_without_valid_baseline_never_deletes(self):
        current = [{"published_name": "oem42.inf", "pids": [0x0D99]}]
        for bad in (None, {}, {"libusb_infs": "bad"}, {"libusb_infs": [{"name": "x"}]}):
            with self.subTest(bad=bad):
                result, calls, clear = self._run_restore(bad, current)
                self.assertEqual(result["removed"], [])
                self.assertTrue(result["errors"])
                self.assertEqual([x["published_name"] for x in result["remaining"]], ["oem42.inf"])
                self.assertFalse(any(c[:2] == ["pnputil", "/delete-driver"] for c in calls))
                self.assertFalse(clear.called)

    def test_restore_without_baseline_and_nothing_installed_is_clean_noop(self):
        result, calls, _clear = self._run_restore(None, [])
        self.assertEqual(result, {"removed": [], "remaining": [], "errors": []})
        self.assertEqual(calls, [])

    def test_restore_cli_exit_code_reflects_failure(self):
        with mock.patch.object(sys, "argv", ["win_usb_driver.py", "restore"]):
            for result, want in (
                ({"removed": [], "remaining": [], "errors": []}, 0),
                ({"removed": [], "remaining": [], "errors": ["boom"]}, 1),
                ({"removed": [], "remaining": [{"published_name": "oem42.inf"}], "errors": []}, 1),
            ):
                with self.subTest(result=result):
                    with mock.patch.object(
                        wud, "restore_all_sony_drivers", lambda verbose=True, r=result: r
                    ):
                        self.assertEqual(wud.main(), want)


class SyntaxTests(unittest.TestCase):
    def test_own_python_files_parse(self):
        files = list((ROOT / "host").glob("*.py")) + list((ROOT / "host" / "ram_loader").glob("*.py"))
        files += list((ROOT / "tools").glob("*.py"))
        for path in files:
            with self.subTest(path=path.name):
                ast.parse(path.read_text(encoding="utf-8-sig"), filename=str(path))


if __name__ == "__main__":
    unittest.main()
