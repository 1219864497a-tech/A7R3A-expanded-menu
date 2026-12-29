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


if __name__ == "__main__":
    unittest.main()
