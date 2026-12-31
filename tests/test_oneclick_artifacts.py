"""Offline guards for the one-click injector's default soko artifacts."""

from __future__ import annotations

import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACK = "prebuilt\\oneclick-a7r3a-20261226"


class OneClickArtifactPathTests(unittest.TestCase):
    def test_test_ps1_oneclick_defaults_to_latest_prebuilt_so_ko(self) -> None:
        ps = (ROOT / "test.ps1").read_text(encoding="utf-8-sig")
        self.assertIn(
            f"'lut'     {{ @('{PACK}\\addon_lut.so', 'build\\addon_lut.so', 'dist\\addon_lut.so') }}",
            ps,
        )
        self.assertIn(
            f'Join-Path $root "{PACK}\\a7r3_fl4_r3a.ko"',
            ps,
        )
        self.assertIn("V1.82", ps)

    def test_inject_launcher_and_unload_title_are_current(self) -> None:
        cmd = (ROOT / "一键注入.cmd").read_text(encoding="utf-8-sig")
        self.assertIn('test.ps1" -OneClick', cmd)
        self.assertIn("V1.82", cmd)
        unload = (ROOT / "卸载.cmd").read_text(encoding="utf-8-sig")
        self.assertIn("V1.82", unload)

    def test_injector_cli_default_is_latest_prebuilt(self) -> None:
        inj = (ROOT / "host" / "r3a_inject.py").read_text(encoding="utf-8")
        self.assertIn(
            'default=WS / "prebuilt" / "oneclick-a7r3a-20261226" / "addon_lut.so"',
            inj,
        )

    def test_readme_documents_latest_default(self) -> None:
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        self.assertIn(
            f"默认，{PACK}\\addon_lut.so",
            readme,
        )
        self.assertIn("prebuilt\\oneclick-a7r3a-20261226\\", readme)

    def test_oneclick_manual_zadig_bind_then_restore(self) -> None:
        ps = (ROOT / "test.ps1").read_text(encoding="utf-8-sig")
        driver = ps.split("3a. driver bind", 1)[1].split("One injection per boot", 1)[0]
        self.assertIn("pin-baseline", driver)
        self.assertIn("Start-Process -FilePath $zadig -Wait", driver)
        self.assertIn("check-binding", driver)
        self.assertLess(driver.index("pin-baseline"), driver.index("Start-Process"))
        self.assertLess(driver.index("Start-Process"), driver.index("check-binding"))
        self.assertLess(driver.index("$script:driverBoundHere = $true"),
                        driver.index("Start-Process"))
        self.assertNotIn('"auto-bind"', driver)
        self.assertNotIn('win_usb_driver.py", "auto-bind"', ps)
        # Non-admin must not continue: both Zadig binding and final restore need admin.
        self.assertIn("if (-not $isAdmin)", driver)
        self.assertIn("exit 4", driver)
        # The finally block restores the native driver; keep-driver no longer
        # applies to the manual-Zadig one-click flow.
        self.assertIn("Restore-DriverIfBound", ps)
        self.assertIn("-and (-not $OneClick)", ps)
        self.assertIn("手动绑定已就绪", driver)
        self.assertIn("USBSTOR", driver)

        wud = (ROOT / "host" / "win_usb_driver.py").read_text(encoding="utf-8")
        self.assertIn("def pin_clean_baseline", wud)
        self.assertIn("def check_manual_binding", wud)
        self.assertIn('"pin-baseline"', wud)
        self.assertIn('"check-binding"', wud)
        self.assertIn("probe_libusb_device_fresh", wud)
        self.assertIn("_ensure_driver_backup", wud)

    def test_manual_zadig_flow_is_documented(self) -> None:
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        self.assertIn("自动打开随包 Zadig 2.8", readme)
        self.assertIn("不再走自动绑定", readme)
        self.assertIn("不需要为驱动提示重启 Windows", readme)
        self.assertNotIn("之后永久全自动", readme)
        self.assertNotIn("不用每次手动绑了", readme)
        cmd = (ROOT / "一键注入.cmd").read_text(encoding="utf-8-sig")
        self.assertIn("manual Zadig 2.8 bind", cmd)
        self.assertIn("echo   note   : when Zadig opens", cmd)
        faq = (ROOT / "docs" / "FAQ.md").read_text(encoding="utf-8")
        self.assertIn("向导式手动", faq)
        self.assertIn("无法固定驱动基线", faq)
        self.assertIn("未检测到可用的 libusb-win32 绑定", faq)


if __name__ == "__main__":
    unittest.main()
