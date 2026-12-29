"""V2.10 foundation imported on feat/upstream-sync.

These are source/host checks only: no camera access and no injection.  They pin
the exact resolver files and maps that were taken from V2.10 tag 48ea637 and
ensure the build actually compiles the helper before later stages depend on it.
"""
from __future__ import annotations

import hashlib
import importlib.util
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]

V2_COMMIT = "48ea637f06a491c958b2825aab83631fdef39ee0"
PINNED_ASSETS = {
    "local/core/a7r3_rt.c": "6c9384e07807a6f772974d0f7e84ef2cd75b3f90adfbe881ab697da02e4a96d7",
    "local/core/a7r3_rt.h": "1accb16ab09212d76fbe5da26b5508aed2f7edc8df1adc2451ecf92a67c95ab8",
    "tools/rt_map.json": "63e362b91b4185f38e8681bdad751a9f88d55c9440f9f657e69d3be3737cf372",
    "tools/carry_map.json": "f55f0027502d56960222b5f41cb167f0218a7f46dd6806eff2db1427429ee30c",
    "tools/offsets_r3a.json": "c2da13e3535547f48310078e540b80016246d3234880685a1c7e8e71eb14262b",
}


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def load_gate():
    spec = importlib.util.spec_from_file_location(
        "check_runtime_offsets", ROOT / "tools" / "check_runtime_offsets.py"
    )
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PinnedV2Foundation(unittest.TestCase):
    def test_resolver_and_maps_match_v2_10_tag_exactly(self) -> None:
        self.assertEqual(V2_COMMIT, "48ea637f06a491c958b2825aab83631fdef39ee0")
        for rel, expected in PINNED_ASSETS.items():
            with self.subTest(rel=rel):
                digest = hashlib.sha256((ROOT / rel).read_bytes()).hexdigest()
                self.assertEqual(digest, expected)

    def test_runtime_resolver_is_linked_and_force_included(self) -> None:
        build = read("build.ps1")
        self.assertIn('(Join-Path $src "core\\a7r3_rt.c")', build)
        self.assertIn("'-include', (Join-Path $src \"core\\a7r3_rt.h\")", build)
        header = read("local/core/a7r3_rt.h")
        for api in ("a7r3_rt_func", "a7r3_rt_got", "a7r3_rt_plt"):
            self.assertIn(api + "(", header)

    def test_maps_are_valid_and_only_use_supported_lookup_kinds(self) -> None:
        rt = json.loads(read("tools/rt_map.json"))
        carry = json.loads(read("tools/carry_map.json"))
        offsets = json.loads(read("tools/offsets_r3a.json"))
        self.assertTrue(rt and carry and offsets)
        for key, row in rt.items():
            self.assertIn(row.get("kind"), {"sym", "got"}, key)
            self.assertIsInstance(row.get("sym"), str, key)
            self.assertTrue(row.get("lib") or row.get("from_plt"), key)
        for key, row in carry.items():
            self.assertIsInstance(row.get("value"), int, key)
            self.assertIsInstance(row.get("source"), str, key)
        for row in offsets:
            self.assertIn("verdict", row)
            self.assertIn("k", row)


class RuntimeOffsetGate(unittest.TestCase):
    def test_gate_accepts_the_pinned_map_and_rejects_an_unknown_tuple(self) -> None:
        gate = load_gate()
        known = next(iter(json.loads(read("tools/rt_map.json")).items()))
        row = known[1]
        lib = gate.TAG_FILE.get(
            row.get("from_plt") if row.get("from_plt") else row["lib"],
            row.get("from_plt") if row.get("from_plt") else row["lib"],
        )
        api = "got" if row["kind"] == "got" else ("plt" if row.get("from_plt") else "func")
        call = f'a7r3_rt_{api}("{lib}", "{row["sym"]}");'
        approved = gate.approved_calls()
        self.assertEqual(gate.audit_source(call, "known.c", approved), [])
        problems = gate.audit_source(
            'a7r3_rt_func("libObj.so", "Not_In_The_Verified_Map");',
            "unknown.c",
            approved,
        )
        self.assertEqual(len(problems), 1)
        self.assertIn("Not_In_The_Verified_Map", problems[0])


if __name__ == "__main__":
    unittest.main()
