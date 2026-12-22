from __future__ import annotations

import contextlib
import base64
import hashlib
import io
import json
import os
import re
import shutil
import sys
import types
import unittest
import uuid
import zlib
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "tools"
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import nf10_backup_a7r3a as nb  # noqa: E402


def _block_bytes(blk: int) -> bytes:
    return hashlib.shake_256(f"nf10-a7r3a-test-block-{blk}".encode()).digest(nb.BLK)


def _image_bytes() -> bytes:
    return hashlib.shake_256(b"nf10-a7r3a-offline-image-v1").digest(nb.DEV_SIZE)


def _new_temp_root(tag: str) -> Path:
    root = Path(os.environ.get("TEMP") or os.environ.get("TMP") or "/tmp") / (
        f"nf10_a7r3a_{tag}_{os.getpid()}_{uuid.uuid4().hex[:8]}")
    root.mkdir()
    return root


def _preflight() -> dict:
    return {
        "proc_partitions_line": " 252       10      12288 nflasha10",
        "proc_partitions_sha256": hashlib.sha256(b"synthetic partitions").hexdigest(),
        "proc_cmdline": "(offline test; no camera)",
        "device_node_listing": "brwxrwxrwx    1 0        0         252,  10 May 28  2013 /dev/nflasha10",
        "device_numbers": {"partitions_major": 252, "partitions_minor": 10,
                           "ls_major": 252, "ls_minor": 10, "match": True},
        "tmpfs_mount_line": "none /tmp_bt tmpfs rw 0 0",
        "tmp_bt_mounts_sha256": hashlib.sha256(b"synthetic mounts").hexdigest(),
        "size_gate": {"required_1k_blocks": nb.TARGET_PART_1K_BLOCKS,
                      "observed_1k_blocks": nb.TARGET_PART_1K_BLOCKS,
                      "bytes": nb.DEV_SIZE, "match": True},
        "live_identity_gate": {"only_senser_accepted": True, "accepted_device_class": "FakeSenser",
                               "msc_accepted": False, "auto_switch_to_service_mode": False,
                               "driver_rebind_callback": None, "model_verified_live": False},
    }


def _helper_stub() -> dict:
    return {"file": "(offline test stub)", "size": 0, "sha256": "0" * 64, "md5": "0" * 32}


class ProtocolParsingTests(unittest.TestCase):
    def test_valid_roundtrip_for_first_middle_last_block(self):
        for blk in (0, 1, nb.DEV_BLOCKS - 1):
            data = _block_bytes(blk)
            text = nb.format_block(blk, data)
            self.assertEqual(nb.parse_block(text, blk), data)
            self.assertEqual(nb.parse_block(text.replace("\n", "\r\n"), blk), data)

    def test_full_3072_block_parse_assembly_hashes(self):
        raw = b"".join(_block_bytes(i) for i in range(nb.DEV_BLOCKS))
        image = b"".join(
            nb.parse_block(nb.format_block(i, _block_bytes(i)), i) for i in range(nb.DEV_BLOCKS))
        self.assertEqual(image, raw)
        self.assertEqual(len(image), nb.DEV_SIZE)
        self.assertEqual(hashlib.md5(image).hexdigest(), hashlib.md5(raw).hexdigest())
        self.assertEqual(hashlib.sha256(image).hexdigest(), hashlib.sha256(raw).hexdigest())

    def test_frame_shape_and_crc(self):
        data = _block_bytes(42)
        text = nb.format_block(42, data)
        lines = text.splitlines()
        self.assertEqual(len(lines), 20)
        self.assertEqual(lines[0], "NF10A7R3A 1 3072 4096")
        self.assertEqual(lines[1], "BLK 42")
        self.assertRegex(lines[2], r"^CRC [0-9a-f]{8}$")
        self.assertEqual(int(lines[2][4:], 16), zlib.crc32(data) & 0xFFFFFFFF)
        self.assertEqual(len(lines), 3 + 16 + 1)
        self.assertTrue(all(len(h) == 512 for h in lines[3:19]))
        self.assertEqual(lines[19], "END")
        self.assertEqual(bytes.fromhex("".join(lines[3:19])), data)

    def test_crc_error_rejected(self):
        data = _block_bytes(7)
        lines = nb.format_block(7, data).splitlines()
        hx = lines[3]
        lines[3] = ("0" if hx[0] != "0" else "1") + hx[1:]
        with self.assertRaisesRegex(nb.ProtocolError, "CRC"):
            nb.parse_block("\n".join(lines) + "\n", 7)

    def test_truncated_output_rejected(self):
        text = nb.format_block(7, _block_bytes(7))
        variants = {
            "missing END": text.replace("END\n", ""),
            "short final line": text[:text.rfind("\n", 0, len(text) - 1)] + "\n",
            "half block": "\n".join(text.splitlines()[:10]) + "\n",
            "cut last 5 chars": text[:-5],
        }
        for label, bad in variants.items():
            with self.subTest(label=label):
                with self.assertRaises(nb.ProtocolError):
                    nb.parse_block(bad, 7)

    def test_wrong_block_number_rejected(self):
        data = _block_bytes(9)
        with self.assertRaisesRegex(nb.ProtocolError, "wrong block"):
            nb.parse_block(nb.format_block(8, data), 9)

    def test_wrong_protocol_tag_rejected(self):
        data = _block_bytes(3)
        text = nb.format_block(3, data)
        bad = text.replace("NF10A7R3A 1 3072 4096", "NF10A7R3 1 3072 4096", 1)
        with self.assertRaises(nb.ProtocolError):
            nb.parse_block(bad, 3)

    def test_extra_noise_and_malformed_fields_rejected(self):
        text = nb.format_block(4, _block_bytes(4))
        with self.assertRaises(nb.ProtocolError):
            nb.parse_block(text + "extra\n", 4)
        lines = text.splitlines()
        lines[2] = "CRC 1234"
        with self.assertRaises(nb.ProtocolError):
            nb.parse_block("\n".join(lines) + "\n", 4)
        lines = text.splitlines()
        lines[3] = "g" * 512
        with self.assertRaises(nb.ProtocolError):
            nb.parse_block("\n".join(lines) + "\n", 4)


class SizeGateTests(unittest.TestCase):
    GOOD = ("major minor  #blocks  name\n\n"
            " 254        0     131072 nflasha15\n"
            " 254        2      65536 nflasha2\n"
            " 254        7     262144 nflasha7\n"
            " 254       10      12288 nflasha10\n")

    def test_good_partition_entry_is_12mib(self):
        entry = nb.parse_proc_partitions(self.GOOD)
        self.assertEqual(entry["major"], 254)
        self.assertEqual(entry["minor"], 10)
        self.assertEqual(entry["blocks_1k"], 12288)
        checked = nb.require_target_partition(entry)
        self.assertEqual(checked["bytes"], 12582912)
        self.assertEqual(checked["bytes"], 12 * 1024 * 1024)
        self.assertEqual(checked["block_count"], 3072)
        self.assertEqual(checked["block_size"], 4096)

    def test_wrong_partition_size_is_refused(self):
        for blocks in (1, 6144, 12287, 12289, 16384, 24576, 3072):
            with self.subTest(blocks=blocks):
                text = f"major minor  #blocks  name\n\n 254       10      {blocks} nflasha10\n"
                entry = nb.parse_proc_partitions(text)
                with self.assertRaisesRegex(nb.BackupError, "REFUSING"):
                    nb.require_target_partition(entry)

    def test_missing_duplicate_or_malformed_partition_entry_rejected(self):
        with self.assertRaises(nb.BackupError):
            nb.parse_proc_partitions("major minor  #blocks  name\n\n 254 15 131072 nflasha15\n")
        dup = self.GOOD + " 254       11      12288 nflasha10\n"
        with self.assertRaises(nb.BackupError):
            nb.parse_proc_partitions(dup)
        with self.assertRaises(nb.BackupError):
            nb.parse_proc_partitions(" 254 10 not-a-number nflasha10\n")

    def test_block_device_listing_must_be_block_node(self):
        # Exact shape captured from the A7R3A read-only recon log (build/device_persist_partitions.log).
        good = "brwxrwxrwx    1 0        0         252,  10 May 28  2013 /dev/nflasha10\n"
        info = nb.parse_block_device_listing(good)
        self.assertEqual(info["line"], good.strip())
        self.assertEqual((info["major"], info["minor"]), (252, 10))
        with self.assertRaises(nb.BackupError):
            nb.parse_block_device_listing(good.replace("brwxrwxrwx", "-rwxrwxrwx", 1))
        with self.assertRaises(nb.BackupError):
            nb.parse_block_device_listing(good.replace("brwxrwxrwx", "crwxrwxrwx", 1))
        with self.assertRaises(nb.BackupError):
            nb.parse_block_device_listing("ls: /dev/nflasha10: No such file or directory\n")

    def test_partition_and_ls_device_numbers_must_match(self):
        node = nb.parse_block_device_listing(
            "brwxrwxrwx    1 0        0         252,  10 May 28  2013 /dev/nflasha10\n")
        entry = nb.parse_proc_partitions(
            "major minor  #blocks  name\n\n 252       10      12288 nflasha10\n")
        info = nb.require_device_numbers(entry, node)
        self.assertEqual(info, {"partitions_major": 252, "partitions_minor": 10,
                                "ls_major": 252, "ls_minor": 10, "match": True})
        wrong_entry = nb.parse_proc_partitions(
            "major minor  #blocks  name\n\n 252       11      12288 nflasha10\n")
        with self.assertRaisesRegex(nb.BackupError, "device-number mismatch"):
            nb.require_device_numbers(wrong_entry, node)

    def test_tmp_bt_must_be_tmpfs(self):
        self.assertEqual(nb.parse_tmp_bt_tmpfs("none /tmp_bt tmpfs rw 0 0\n"), "none /tmp_bt tmpfs rw 0 0")
        with self.assertRaises(nb.BackupError):
            nb.parse_tmp_bt_tmpfs("/dev/nflasha10 /tmp_bt vfat rw 0 0\n")
        with self.assertRaises(nb.BackupError):
            nb.parse_tmp_bt_tmpfs("")

    def test_device_md5_output_must_be_for_nflasha10(self):
        h = "0123456789abcdef0123456789abcdef"
        self.assertEqual(nb.parse_device_md5(f"{h}  /dev/nflasha10\n"), h)
        for bad in (f"{h}  /dev/nflasha15\n", f"{h.upper()}  /dev/nflasha10\n", "no md5 here\n"):
            with self.subTest(bad=bad):
                with self.assertRaises(nb.BackupError):
                    nb.parse_device_md5(bad)


class CameraCommandAllowListTests(unittest.TestCase):
    VALID = (
        "/bin/busybox cat /proc/partitions",
        "/bin/busybox cat /proc/cmdline",
        "/bin/busybox ls -l /dev/nflasha10",
        "/bin/busybox grep ' /tmp_bt ' /proc/mounts",
        "/bin/busybox md5sum /dev/nflasha10",
        "/bin/busybox md5sum /tmp_bt/nf10h_a7r3a",
        "if [ -f /tmp_bt/nf10h_a7r3a ]; then /bin/busybox md5sum /tmp_bt/nf10h_a7r3a; fi",
        "/bin/busybox chmod 700 /tmp_bt/nf10h_a7r3a; echo RC_$?",
        "echo QUJD | /bin/busybox base64 -d > /tmp_bt/nf10h_a7r3a",
        "echo QUJD | /bin/busybox base64 -d >> /tmp_bt/nf10h_a7r3a",
        "/tmp_bt/nf10h_a7r3a 0",
        "/tmp_bt/nf10h_a7r3a 3071",
        "/bin/busybox rm -f /tmp_bt/nf10h_a7r3a; echo RC_$?",
    )
    INVALID = (
        "/tmp_bt/nf10h_a7r3a 3072",
        "/tmp_bt/nf10h_a7r3a -1",
        "/tmp_bt/nf10h_a7r3a 0; cat /etc/passwd",
        "/tmp_bt/nf10h_a7r3a 00",
        "/tmp_bt/nf10h_a7r3a 1 2",
        "/bin/busybox md5sum /dev/nflasha15",
        "/bin/busybox md5sum /dev/nflasha10; reboot",
        "/bin/busybox dd if=/dev/nflasha10 of=/tmp_bt/x",
        "echo QUJD | /bin/busybox base64 -d > /etc/ld.so.preload",
        "echo QUJD | /bin/busybox base64 -d > /tmp_bt/other",
        "echo QUJD; reboot | /bin/busybox base64 -d > /tmp_bt/nf10h_a7r3a",
        ": > /tmp_bt/nf10h_a7r3a",
        "/bin/busybox chmod 777 /tmp_bt/nf10h_a7r3a; echo RC_$?",
        "/bin/busybox rm -f /tmp_bt/nf10h_a7r3a",
        "/bin/busybox rm -f /tmp_bt/nf10h_a7r3a; echo RC_0",
        "/bin/busybox rm -f /tmp_bt/nf10h_a7r3a; echo RC_$?; reboot",
        "/bin/busybox rm -f /tmp_bt/nf10h_a7r3a /etc/ld.so.preload",
        "cat /etc/ld.so.preload",
        "/bin/busybox rm /etc/ld.so.preload",
    )

    def test_valid_commands(self):
        for cmd in self.VALID:
            with self.subTest(cmd=cmd):
                nb.assert_camera_cmd(cmd)
        self.assertEqual(nb.cleanup_command(), "/bin/busybox rm -f /tmp_bt/nf10h_a7r3a; echo RC_$?")

    def test_everything_else_is_refused(self):
        for cmd in self.INVALID:
            with self.subTest(cmd=cmd):
                with self.assertRaises(ValueError):
                    nb.assert_camera_cmd(cmd)


class ManifestAndBackupTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.root = _new_temp_root("manifest")
        cls.image = _image_bytes()
        cls.md5 = hashlib.md5(cls.image).hexdigest()
        cls.sha = hashlib.sha256(cls.image).hexdigest()
        cls.set_dir = cls.root / "set"
        cls.result = nb.write_backup_set(
            cls.set_dir, cls.image, device_md5_before=cls.md5, device_md5_after=cls.md5,
            preflight=_preflight(), helper=_helper_stub(), stamp="TESTSTAMP",
            created_utc="2026-12-21T00:00:00Z")
        cls.primary = cls.set_dir / "primary"
        cls.secondary = cls.set_dir / "secondary"

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.root, ignore_errors=True)

    def _copy_primary(self, name: str) -> Path:
        dst = self.root / f"{name}_{uuid.uuid4().hex[:8]}"
        shutil.copytree(self.primary, dst)
        return dst

    def _copy_set(self, name: str) -> Path:
        dst = self.root / f"{name}_{uuid.uuid4().hex[:8]}"
        shutil.copytree(self.set_dir, dst)
        return dst

    def test_backup_layout_and_two_byte_identical_copies(self):
        for d in (self.primary, self.secondary):
            for name in ("nflasha10.bin", "manifest.json", "metadata.json", "SHA256SUMS"):
                self.assertTrue((d / name).is_file(), f"{d}/{name}")
        self.assertEqual((self.primary / "nflasha10.bin").read_bytes(), self.image)
        self.assertEqual((self.secondary / "nflasha10.bin").read_bytes(), self.image)
        for name in ("nflasha10.bin", "manifest.json", "metadata.json", "SHA256SUMS"):
            self.assertEqual((self.primary / name).read_bytes(), (self.secondary / name).read_bytes())
        backup = json.loads((self.set_dir / "backup.json").read_text(encoding="utf-8"))
        self.assertEqual(backup["format"], "nf10-a7r3a-backup-set-v1")
        self.assertEqual(backup["run_id"], "TESTSTAMP")
        self.assertEqual(backup["image_sha256"], self.sha)
        self.assertEqual(backup["image_md5"], self.md5)
        self.assertEqual(backup["image_bytes"], nb.DEV_SIZE)
        self.assertEqual([c["name"] for c in backup["copies"]], ["primary", "secondary"])
        self.assertTrue(all(c["verified"] is True for c in backup["copies"]))
        self.assertTrue(self.result["primary_verified"] and self.result["secondary_verified"])
        self.assertTrue((self.set_dir / "backup.json.sha256").is_file())
        raw = (self.set_dir / "backup.json").read_bytes()
        side = (self.set_dir / "backup.json.sha256").read_text(encoding="ascii").strip()
        self.assertEqual(side, f"{hashlib.sha256(raw).hexdigest()}  backup.json")
        self.assertEqual(self.result["backup_json_sha256"], hashlib.sha256(raw).hexdigest())
        self.assertTrue(self.result["set_verified"])

    def test_manifest_lists_all_3072_block_crcs_matching_image(self):
        manifest = json.loads((self.primary / "manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["format"], nb.MANIFEST_FORMAT)
        self.assertEqual(manifest["block_count"], 3072)
        self.assertEqual(manifest["block_size"], 4096)
        self.assertEqual(manifest["image_bytes"], 12582912)
        self.assertEqual(len(manifest["blocks"]), 3072)
        self.assertEqual(manifest["image_md5"], self.md5)
        self.assertEqual(manifest["image_sha256"], self.sha)
        for i in (0, 1, 1000, 3071):
            want = zlib.crc32(self.image[i * nb.BLK:(i + 1) * nb.BLK]) & 0xFFFFFFFF
            self.assertEqual(manifest["blocks"][i], f"{want:08x}")
        metadata = json.loads((self.primary / "metadata.json").read_text(encoding="utf-8"))
        man_raw = (self.primary / "manifest.json").read_bytes()
        self.assertEqual(metadata["manifest_sha256"], hashlib.sha256(man_raw).hexdigest())
        self.assertEqual(metadata["device_md5_before"], self.md5)
        self.assertEqual(metadata["device_md5_after"], self.md5)
        self.assertEqual(metadata["image_md5"], self.md5)
        self.assertEqual(metadata["image_sha256"], self.sha)
        self.assertEqual(metadata["target"]["model"], "ILCE-7RM3A")
        self.assertEqual(metadata["target"]["partition_1k_blocks"], 12288)
        self.assertIs(metadata["target"]["model_verified_live"], False)
        self.assertIs(metadata["restore"]["implemented"], False)

    def test_verify_both_copies_passes(self):
        for copy_dir in (self.primary, self.secondary):
            report = nb.verify_image(copy_dir / "nflasha10.bin")
            self.assertTrue(report["ok"])
            self.assertEqual(report["blocks_verified"], 3072)
            self.assertEqual(report["image_sha256"], self.sha)
            self.assertEqual(report["image_md5"], self.md5)
            self.assertIs(report.get("set_verified"), True)
        sums = (self.primary / "SHA256SUMS").read_text(encoding="ascii").splitlines()
        listed = dict(reversed(line.split("  ", 1)) for line in sums)
        self.assertEqual(listed["nflasha10.bin"], self.sha)
        self.assertEqual(listed["manifest.json"], hashlib.sha256(
            (self.primary / "manifest.json").read_bytes()).hexdigest())
        self.assertEqual(listed["metadata.json"], hashlib.sha256(
            (self.primary / "metadata.json").read_bytes()).hexdigest())

    def test_wrong_image_size_rejected(self):
        for cut in (1, 4096, nb.DEV_SIZE - 4096):
            with self.subTest(cut=cut):
                d = self._copy_primary("size")
                p = d / "nflasha10.bin"
                p.write_bytes(self.image[:len(self.image) - cut] if cut < 4096 else self.image[:cut])
                with self.assertRaisesRegex(nb.BackupError, "size"):
                    nb.verify_image(p)

    def test_tampered_image_byte_rejected(self):
        d = self._copy_primary("tamper_image")
        p = d / "nflasha10.bin"
        b = bytearray(p.read_bytes())
        b[1000000] ^= 0xFF
        p.write_bytes(bytes(b))
        with self.assertRaisesRegex(nb.BackupError, "CRC32|md5|sha256"):
            nb.verify_image(p)

    def test_tampered_manifest_rejected(self):
        d = self._copy_primary("tamper_manifest")
        man = json.loads((d / "manifest.json").read_text(encoding="utf-8"))
        man["blocks"][10] = "00000000" if man["blocks"][10] != "00000000" else "00000001"
        (d / "manifest.json").write_bytes(nb._json_bytes(man))
        with self.assertRaisesRegex(nb.BackupError, "manifest_sha256"):
            nb.verify_image(d / "nflasha10.bin")

    def test_manifest_crc_is_checked_even_if_metadata_binding_is_recomputed(self):
        d = self._copy_primary("tamper_crc")
        (d / "SHA256SUMS").unlink()
        man = json.loads((d / "manifest.json").read_text(encoding="utf-8"))
        man["blocks"][0] = "00000000" if man["blocks"][0] != "00000000" else "00000001"
        raw = nb._json_bytes(man)
        (d / "manifest.json").write_bytes(raw)
        meta = json.loads((d / "metadata.json").read_text(encoding="utf-8"))
        meta["manifest_sha256"] = hashlib.sha256(raw).hexdigest()
        (d / "metadata.json").write_bytes(nb._json_bytes(meta))
        with self.assertRaisesRegex(nb.BackupError, "CRC32"):
            nb.verify_image(d / "nflasha10.bin", require_sums=False)

    def test_tampered_metadata_hashes_rejected(self):
        d = self._copy_primary("tamper_metadata")
        meta = json.loads((d / "metadata.json").read_text(encoding="utf-8"))
        meta["image_sha256"] = "f" * 64
        (d / "metadata.json").write_bytes(nb._json_bytes(meta))
        with self.assertRaisesRegex(nb.BackupError, "image_sha256"):
            nb.verify_image(d / "nflasha10.bin")

    def test_tampered_sha256sums_rejected(self):
        d = self._copy_primary("tamper_sums")
        p = d / "SHA256SUMS"
        lines = p.read_text(encoding="ascii").splitlines()
        h, name = lines[1].split("  ", 1)
        lines[1] = ("f" * 64) + "  " + name
        p.write_text("\n".join(lines) + "\n", encoding="ascii", newline="\n")
        with self.assertRaisesRegex(nb.BackupError, "SHA256SUMS"):
            nb.verify_image(d / "nflasha10.bin")

    def test_verify_requires_sha256sums_by_default_and_cli_allow_no_sum(self):
        d = self._copy_primary("no_sums")
        (d / nb.SHA256SUMS_NAME).unlink()
        with self.assertRaisesRegex(nb.BackupError, "SHA256SUMS"):
            nb.verify_image(d / nb.IMAGE_NAME)
        self.assertTrue(nb.verify_image(d / nb.IMAGE_NAME, require_sums=False)["ok"])
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = nb.main(["--verify", str(d / nb.IMAGE_NAME)])
        self.assertNotEqual(rc, 0)
        self.assertIn("SHA256SUMS", err.getvalue())
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = nb.main(["--verify", str(d / nb.IMAGE_NAME), "--allow-no-sum"])
        self.assertEqual(rc, 0, err.getvalue())
        self.assertIn("[ok] verified", out.getvalue())

    def test_backup_json_sidecar_and_hash_bindings_are_verified(self):
        rep = nb.verify_backup_set(self.set_dir)
        self.assertTrue(rep["ok"])
        self.assertEqual(rep["image_sha256"], self.sha)
        self.assertEqual(rep["backup_json_sha256"],
                         hashlib.sha256((self.set_dir / "backup.json").read_bytes()).hexdigest())
        # Sidecar mismatch must be refused.
        d1 = self._copy_set("bind_sidecar")
        (d1 / nb.BACKUP_JSON_SHA256_NAME).write_text("0" * 64 + "  backup.json\n", encoding="ascii")
        with self.assertRaisesRegex(nb.BackupError, "backup.json.sha256"):
            nb.verify_image(d1 / "primary" / nb.IMAGE_NAME)
        # Even with a recomputed sidecar, a backup.json hash-binding mismatch must be refused.
        d2 = self._copy_set("bind_hash")
        bp = d2 / "backup.json"
        obj = json.loads(bp.read_text(encoding="utf-8"))
        obj["copies"][0]["image_sha256"] = "f" * 64
        raw = nb._json_bytes(obj)
        bp.write_bytes(raw)
        (d2 / nb.BACKUP_JSON_SHA256_NAME).write_bytes(
            (hashlib.sha256(raw).hexdigest() + "  backup.json\n").encode("ascii"))
        with self.assertRaisesRegex(nb.BackupError, "hash binding"):
            nb.verify_image(d2 / "primary" / nb.IMAGE_NAME)
        with self.assertRaisesRegex(nb.BackupError, "hash binding"):
            nb.verify_backup_set(d2)

    def test_writer_refuses_inconsistent_or_wrong_size_images(self):
        out = self.root / "must_not_exist"
        with self.assertRaises(nb.BackupError):
            nb.write_backup_set(out, self.image[:-1], device_md5_before=self.md5,
                                device_md5_after=self.md5, preflight=_preflight(),
                                helper=_helper_stub(), stamp="X")
        self.assertFalse(out.exists())
        with self.assertRaisesRegex(nb.BackupError, "md5"):
            nb.write_backup_set(out, self.image, device_md5_before=self.md5,
                                device_md5_after="0" * 32, preflight=_preflight(),
                                helper=_helper_stub(), stamp="X")
        self.assertFalse(out.exists())

    def test_existing_output_directory_is_never_overwritten(self):
        before = (self.primary / "nflasha10.bin").read_bytes()
        with self.assertRaisesRegex(nb.BackupError, "already exists"):
            nb.write_backup_set(self.set_dir, self.image, device_md5_before=self.md5,
                                device_md5_after=self.md5, preflight=_preflight(),
                                helper=_helper_stub(), stamp="AGAIN")
        self.assertEqual((self.primary / "nflasha10.bin").read_bytes(), before)

    def test_restore_plan_is_text_only_and_says_not_implemented(self):
        report = nb.verify_image(self.primary / "nflasha10.bin")
        text = nb.restore_plan_text(report)
        self.assertIn("NOT EXECUTED", text)
        self.assertIn("NO camera write/restore path", text)
        self.assertIn("No camera was contacted", text)
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = nb.main(["--restore-plan", str(self.primary / "nflasha10.bin")])
        self.assertEqual(rc, 0, err.getvalue())
        self.assertIn("NOT EXECUTED", out.getvalue())

    def test_cli_verify_and_self_test(self):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = nb.main(["--verify", str(self.secondary / "nflasha10.bin")])
        self.assertEqual(rc, 0, err.getvalue())
        self.assertIn("[ok] verified", out.getvalue())
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            ok = nb.self_test()
        self.assertTrue(ok, err.getvalue())
        self.assertIn("ALL PASS", out.getvalue())

    def test_backup_without_confirm_never_calls_camera_path(self):
        out = self.root / "not_created_by_refused_backup"
        err = io.StringIO()
        with mock.patch.object(nb, "backup_from_camera", side_effect=AssertionError("camera path called")):
            with contextlib.redirect_stderr(err):
                rc = nb.main(["--backup", str(out)])
        self.assertEqual(rc, 3)
        self.assertIn("refused", err.getvalue())
        self.assertFalse(out.exists())

    def test_smoke_without_confirm_never_calls_camera_path(self):
        err = io.StringIO()
        with mock.patch.object(nb, "smoke_from_camera", side_effect=AssertionError("camera path called")):
            with contextlib.redirect_stderr(err):
                rc = nb.main(["--smoke-a7r3a"])
        self.assertEqual(rc, 3)
        self.assertIn("refused", err.getvalue())


class HelperStaticAndBuildTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not nb.HELPER_ELF.is_file():
            try:
                nb.build_helper(nb.BUILD_DIR)
            except Exception as exc:  # no compiler and no existing artifact
                raise unittest.SkipTest(f"helper ELF unavailable and cannot be built offline: {exc}")
        cls.elf = nb.HELPER_ELF.read_bytes()

    def test_source_static_read_only_assertions(self):
        text = nb.SRC.read_text(encoding="utf-8")
        summary = nb.assert_helper_source_readonly(text)
        self.assertEqual(summary["write_max"], 513)
        self.assertEqual(summary["nr"], nb.ALLOWED_HELPER_SYSCALLS)
        code = nb.strip_c_comments(text)
        for token in ("O_WRONLY", "O_RDWR", "O_CREAT", "O_TRUNC", "O_APPEND", "openat",
                      "unlink", "rename", "mount", "ioctl", "mmap", "execve", "system"):
            self.assertNotRegex(code, r"\b" + token + r"\b", token)
        self.assertIn("sc3(NR_WRITE, 1,", code)
        self.assertIn("want > NF_WRITE_MAX", code)
        self.assertEqual(len(__import__("re").findall(r"\bsvc\s+#0\b", code)), 2)

    def test_source_static_assertion_rejects_a_write_flag(self):
        text = nb.SRC.read_text(encoding="utf-8")
        mutated = text.replace("0 /* read-only */", "O_RDWR", 1)
        with self.assertRaises(nb.BackupError):
            nb.assert_helper_source_readonly(mutated)
        mutated = text.replace("sc3(NR_WRITE, 1,", "sc3(NR_WRITE, 3,", 1)
        with self.assertRaises(nb.BackupError):
            nb.assert_helper_source_readonly(mutated)

    def test_compiled_helper_is_static_arm_exec_without_bss_and_matches_pin(self):
        info = nb.check_elf(self.elf)
        self.assertEqual(info["e_type"], 2)
        self.assertEqual(info["e_machine"], 40)
        self.assertEqual(len(info["loads"]), 1)
        load = info["loads"][0]
        self.assertEqual(load["filesz"], load["memsz"])
        self.assertFalse(load["flags"] & 2)
        self.assertLessEqual(len(self.elf), nb.MAX_ELF)
        self.assertEqual(len(self.elf), nb.HELPER_SIZE)
        self.assertEqual(hashlib.sha256(self.elf).hexdigest(), nb.HELPER_SHA256)
        self.assertEqual(self.elf[:4], b"\x7fELF")
        self.assertIn(b"/dev/nflasha10", self.elf)
        self.assertIn(nb.PROTO.encode(), self.elf)
        # No O_WRONLY/O_RDWR text and no writable .data/.bss in the stripped helper
        for token in (b"O_WRONLY", b"O_RDWR", b"O_CREAT"):
            self.assertNotIn(token, self.elf)
        for section in (b".bss", b".data"):
            self.assertNotIn(section, self.elf)

    def test_build_report_matches_current_source_and_elf(self):
        report = json.loads((nb.BUILD_DIR / "helper-build.json").read_text(encoding="utf-8"))
        self.assertTrue(report["built"])
        self.assertEqual(report["size"], len(self.elf))
        self.assertEqual(report["sha256"], hashlib.sha256(self.elf).hexdigest())
        self.assertEqual(report["source_sha256"], hashlib.sha256(nb.SRC.read_bytes()).hexdigest())
        self.assertIn("zig", report["compiler"].lower())
        self.assertEqual(report["compiler_version"], "0.17.1")

    def test_check_elf_rejects_non_arm_or_tampered_elf(self):
        with self.assertRaises(nb.BackupError):
            nb.check_elf(b"not an elf")
        bad = bytearray(self.elf)
        bad[18] = 3  # e_machine -> x86
        with self.assertRaises(nb.BackupError):
            nb.check_elf(bytes(bad))

    def test_offline_rebuild_is_byte_identical_if_toolchain_present(self):
        if nb.find_zig() is None and not shutil.which("clang"):
            self.skipTest("no zig/clang on this host")
        tmp = nb.BUILD_DIR / f"_test_rebuild_{os.getpid()}_{uuid.uuid4().hex[:8]}"
        try:
            built = nb.build_helper(tmp)
            self.assertEqual(built.read_bytes(), self.elf)
            report = json.loads((tmp / "helper-build.json").read_text(encoding="utf-8"))
            self.assertEqual(report["size"], nb.HELPER_SIZE)
            self.assertEqual(report["sha256"], nb.HELPER_SHA256)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class RealUploadTmpbtCompatibilityTests(unittest.TestCase):
    def test_allowlist_accepts_every_upload_tmpbt_fallback_command(self):
        """Exercise the real deploy_ram.upload_tmpbt against a fake /tmp_bt (no camera)."""
        host = str(ROOT / "host")
        if host not in sys.path:
            sys.path.insert(0, host)
        import deploy_ram as D

        elf = nb.HELPER_ELF.read_bytes() if nb.HELPER_ELF.is_file() else b"helper-bytes"
        want_md5 = hashlib.md5(elf).hexdigest()
        state = {"buf": b"", "cmds": []}

        def sh(cmd, timeout=15):
            nb.assert_camera_cmd(cmd)  # every command of the real uploader must be allow-listed
            state["cmds"].append(cmd)
            if cmd.startswith("if [ -f "):
                return ""
            if cmd.startswith("echo "):
                b64 = cmd.split(" ", 1)[1].split(" | ", 1)[0]
                part = base64.b64decode(b64)
                if " > " in cmd:
                    state["buf"] = part
                else:
                    state["buf"] += part
                return ""
            if cmd == f"/bin/busybox md5sum {nb.REMOTE}":
                return f"{hashlib.md5(state['buf']).hexdigest()}  {nb.REMOTE}\n"
            if cmd == f"/bin/busybox chmod 700 {nb.REMOTE}; echo RC_$?":
                return "RC_0\n"
            raise AssertionError(f"unexpected upload command: {cmd!r}")

        class Backend:
            def writeFile(self, path, stream):
                raise RuntimeError("force the base64 shell fallback (no camera/USB)")

        D.upload_tmpbt(Backend(), sh, nb.REMOTE, elf, executable=True)
        self.assertEqual(state["buf"], elf)
        self.assertEqual(want_md5, hashlib.md5(state["buf"]).hexdigest())
        self.assertGreater(len(state["cmds"]), 2)
        self.assertTrue(any(c.startswith("echo ") for c in state["cmds"]))


class _FakeSonySenserDevice:
    pass


class _FakeMscDevice:
    """Non-Senser node: must be rejected before any command or _open_terminal call."""

    def __init__(self):
        self.commands = []

    def sh(self, cmd, timeout=None):
        raise AssertionError("no command may be sent to an MSC/non-Senser node")


class _FakeSenserCamera(_FakeSonySenserDevice):
    """Offline stand-in for the camera shell + helper store (no USB, no ARM execution)."""

    PARTITIONS = ("major minor  #blocks  name\n\n"
                  " 252        0     131072 nflasha15\n"
                  " 252        7     262144 nflasha7\n"
                  " 252       10      12288 nflasha10\n")

    def __init__(self, device: bytes):
        self.device = bytearray(device)
        self.files = {}
        self.commands = []
        self.blocks_run = []
        self.run_count = 0
        self.md5_dev_count = 0
        self.mutate_after_first_md5 = False
        self.cleanup_rc = 0
        self.partitions = self.PARTITIONS

    def sh(self, cmd: str, timeout=None) -> str:
        nb.assert_camera_cmd(cmd)
        self.commands.append(cmd)
        if cmd == "/bin/busybox cat /proc/partitions":
            return self.partitions
        if cmd == "/bin/busybox cat /proc/cmdline":
            return "console=ttyS0 fake-a7r3a-cmdline\n"
        if cmd == "/bin/busybox ls -l /dev/nflasha10":
            return "brwxrwxrwx    1 0        0         252,  10 May 28  2013 /dev/nflasha10\n"
        if cmd == "/bin/busybox grep ' /tmp_bt ' /proc/mounts":
            return "none /tmp_bt tmpfs rw 0 0\n"
        if cmd == "/bin/busybox md5sum /dev/nflasha10":
            self.md5_dev_count += 1
            if self.mutate_after_first_md5 and self.md5_dev_count == 2:
                self.device[0] ^= 0xFF
            return f"{hashlib.md5(bytes(self.device)).hexdigest()}  /dev/nflasha10\n"
        if cmd.startswith("if [ -f "):
            if nb.REMOTE in self.files:
                return self.sh(f"/bin/busybox md5sum {nb.REMOTE}", timeout)
            return ""
        if cmd == f"/bin/busybox md5sum {nb.REMOTE}":
            if nb.REMOTE not in self.files:
                return ""
            return f"{hashlib.md5(self.files[nb.REMOTE]).hexdigest()}  {nb.REMOTE}\n"
        if cmd.startswith("echo "):
            b64 = cmd.split(" ", 1)[1].split(" | ", 1)[0]
            part = base64.b64decode(b64)
            if "base64 -d > " in cmd:
                self.files[nb.REMOTE] = part
            else:
                self.files[nb.REMOTE] += part
            return ""
        if cmd == f"/bin/busybox chmod 700 {nb.REMOTE}; echo RC_$?":
            return "RC_0\n"
        if cmd == nb.cleanup_command():
            if self.cleanup_rc == 0:
                self.files.pop(nb.REMOTE, None)
            return f"RC_{self.cleanup_rc}\n"
        m = re.fullmatch(re.escape(nb.REMOTE) + r" (\d+)", cmd)
        if m:
            if nb.REMOTE not in self.files:
                raise AssertionError("helper binary is not on the fake /tmp_bt")
            blk = int(m.group(1))
            self.run_count += 1
            self.blocks_run.append(blk)
            # The real helper would print framing for the device bytes; emulate that output only.
            return nb.format_block(blk, bytes(self.device[blk * nb.BLK:(blk + 1) * nb.BLK]))
        raise AssertionError(f"unhandled fake camera command: {cmd!r}")


def _fake_host_modules():
    D = types.ModuleType("deploy_ram")

    class Drivers:
        def __init__(self, camera):
            self.camera = camera

        def __enter__(self):
            return self.camera

        def __exit__(self, *exc):
            return False

    D.SonySenserDevice = _FakeSonySenserDevice
    D.getDevice = lambda driver: _fake_host_modules.current_camera
    D.open_usb_drivers = lambda: Drivers(_fake_host_modules.current_camera)
    D.shell_command = lambda dev, cmd, timeout=15: dev.sh(cmd, timeout)
    D.SenserPlatformBackend = lambda dev: dev
    D.SonySenserCamera = lambda dev: dev

    def upload_tmpbt(backend, sh, remote_path, data, executable=False):
        want = hashlib.md5(data).hexdigest()
        cur = sh(f"if [ -f {remote_path} ]; then /bin/busybox md5sum {remote_path}; fi")
        if not cur.strip().startswith(want + "  "):
            text = base64.b64encode(data).decode("ascii")
            parts = [text[i:i + 640] for i in range(0, len(text), 640)] or [""]
            for i, part in enumerate(parts):
                redir = ">" if i == 0 else ">>"
                sh(f"echo {part} | /bin/busybox base64 -d {redir} {remote_path}")
            got = sh(f"/bin/busybox md5sum {remote_path}")
            if not got.strip().startswith(want + "  "):
                raise RuntimeError("fake upload md5 mismatch")
        if executable:
            sh(f"/bin/busybox chmod 700 {remote_path}; echo RC_$?")

    D.upload_tmpbt = upload_tmpbt
    R = types.ModuleType("r3a_inject")
    calls = []

    def _forbidden_wait_callback():
        raise AssertionError("R._senser_wait_callback must not be used")

    def _open_terminal(D_, driver, force, wait, require_model=True, model_verified=False):
        if force or require_model:
            raise AssertionError("fake host expects force=False, require_model=False")
        if wait is not None:
            raise AssertionError("on_wait must be None: no driver rebind / auto-switch")
        calls.append(type(driver).__name__)
        return driver

    R._senser_wait_callback = _forbidden_wait_callback
    R._open_terminal = _open_terminal
    _fake_host_modules.open_calls = calls
    return D, R


_fake_host_modules.current_camera = None
_fake_host_modules.open_calls = []


class BackupOrchestrationOfflineTests(unittest.TestCase):
    """Drive backup_from_camera with fake host modules; never imports USB or runs ARM code."""

    @classmethod
    def setUpClass(cls):
        cls.root = _new_temp_root("orchestration")

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.root, ignore_errors=True)

    def _run(self, camera, out_name):
        D, R = _fake_host_modules()
        _fake_host_modules.current_camera = camera
        out = self.root / out_name
        with mock.patch.dict(sys.modules, {"deploy_ram": D, "r3a_inject": R}):
            result = nb.backup_from_camera(out, confirm_a7r3a=True, stamp="FAKE")
        return out, result

    def test_fake_camera_read_only_flow_writes_and_verifies_two_copies(self):
        device = _image_bytes()
        cam = _FakeSenserCamera(device)
        out, result = self._run(cam, "fake_good")
        self.assertTrue(result["primary_verified"] and result["secondary_verified"])
        self.assertEqual((out / "primary" / "nflasha10.bin").read_bytes(), device)
        self.assertEqual((out / "secondary" / "nflasha10.bin").read_bytes(), device)
        self.assertEqual(cam.run_count, nb.DEV_BLOCKS)
        self.assertNotIn(nb.REMOTE, cam.files)  # helper removed from tmpfs by cleanup
        self.assertTrue(any("base64 -d" in c for c in cam.commands))
        self.assertIn(nb.cleanup_command(), cam.commands)
        self.assertEqual(result["cleanup"]["rc"], 0)
        self.assertTrue(result["cleanup"]["ok"])
        rep = nb.verify_image(out / "primary" / "nflasha10.bin")
        self.assertEqual(rep["image_sha256"], hashlib.sha256(device).hexdigest())
        meta = json.loads((out / "primary" / "metadata.json").read_text(encoding="utf-8"))
        self.assertEqual(meta["device_md5_before"], meta["device_md5_after"])
        self.assertEqual(meta["preflight"]["proc_partitions_line"].split()[-1], "nflasha10")
        self.assertEqual(meta["preflight"]["size_gate"]["observed_1k_blocks"], 12288)
        self.assertEqual(meta["preflight"]["device_numbers"],
                         {"partitions_major": 252, "partitions_minor": 10,
                          "ls_major": 252, "ls_minor": 10, "match": True})
        gate = meta["preflight"]["live_identity_gate"]
        self.assertIs(gate["only_senser_accepted"], True)
        self.assertIs(gate["msc_accepted"], False)
        self.assertIs(gate["auto_switch_to_service_mode"], False)
        self.assertIsNone(gate["driver_rebind_callback"])
        self.assertEqual(gate["accepted_device_class"], "_FakeSenserCamera")
        self.assertTrue(meta["preflight"]["helper_cleanup"]["ok"])

    def test_fake_camera_wrong_partition_size_refused_before_upload(self):
        cam = _FakeSenserCamera(_image_bytes())
        cam.partitions = ("major minor  #blocks  name\n\n 252       10       6144 nflasha10\n")
        out = self.root / "fake_wrong_size"
        D, R = _fake_host_modules()
        _fake_host_modules.current_camera = cam
        with mock.patch.dict(sys.modules, {"deploy_ram": D, "r3a_inject": R}):
            with self.assertRaisesRegex(nb.BackupError, "REFUSING"):
                nb.backup_from_camera(out, confirm_a7r3a=True, stamp="FAKE")
        self.assertFalse(out.exists())
        self.assertEqual(cam.commands, ["/bin/busybox cat /proc/partitions"])
        self.assertEqual(cam.run_count, 0)
        self.assertNotIn(nb.REMOTE, cam.files)

    def test_fake_camera_md5_change_mid_read_refused_and_helper_cleaned(self):
        cam = _FakeSenserCamera(_image_bytes())
        cam.mutate_after_first_md5 = True
        out = self.root / "fake_mutated"
        with self.assertRaisesRegex(nb.BackupError, "device changed during the read"):
            self._run(cam, "fake_mutated")
        self.assertFalse(out.exists())
        self.assertFalse((self.root / "fake_mutated.partial").exists())
        self.assertEqual(cam.run_count, nb.DEV_BLOCKS)
        self.assertNotIn(nb.REMOTE, cam.files)
        self.assertIn(nb.cleanup_command(), cam.commands)

    def test_fake_camera_msc_node_is_rejected_before_terminal_or_upload(self):
        msc = _FakeMscDevice()
        out = self.root / "fake_msc"
        D, R = _fake_host_modules()
        _fake_host_modules.current_camera = msc
        with mock.patch.dict(sys.modules, {"deploy_ram": D, "r3a_inject": R}):
            with self.assertRaisesRegex(nb.BackupError, "not SonySenserDevice"):
                nb.backup_from_camera(out, confirm_a7r3a=True, stamp="FAKE")
        self.assertFalse(out.exists())
        self.assertEqual(msc.commands, [])
        self.assertEqual(_fake_host_modules.open_calls, [])
        self.assertNotIn(nb.REMOTE, msc.__dict__.get("files", {}))

    def test_fake_camera_smoke_also_rejects_msc_before_terminal(self):
        msc = _FakeMscDevice()
        D, R = _fake_host_modules()
        _fake_host_modules.current_camera = msc
        with mock.patch.dict(sys.modules, {"deploy_ram": D, "r3a_inject": R}):
            with self.assertRaisesRegex(nb.BackupError, "not SonySenserDevice"):
                nb.smoke_from_camera(confirm_a7r3a=True)
        self.assertEqual(msc.commands, [])
        self.assertEqual(_fake_host_modules.open_calls, [])

    def test_fake_camera_smoke_reads_only_first_and_last_blocks(self):
        device = _image_bytes()
        cam = _FakeSenserCamera(device)
        D, R = _fake_host_modules()
        _fake_host_modules.current_camera = cam
        with mock.patch.dict(sys.modules, {"deploy_ram": D, "r3a_inject": R}):
            summary = nb.smoke_from_camera(confirm_a7r3a=True)
        self.assertTrue(summary["ok"])
        self.assertEqual(summary["mode"], "smoke-a7r3a")
        self.assertEqual(summary["blocks_read"], [0, nb.DEV_BLOCKS - 1])
        self.assertEqual(cam.blocks_run, [0, nb.DEV_BLOCKS - 1])
        self.assertEqual(cam.run_count, 2)
        self.assertEqual(summary["device_kind"], "_FakeSenserCamera")
        self.assertEqual(summary["device_md5_before"], summary["device_md5_after"])
        first, last = 0, nb.DEV_BLOCKS - 1
        self.assertEqual(summary["block_crc32"]["0"],
                         f"{zlib.crc32(device[:nb.BLK]) & 0xFFFFFFFF:08x}")
        self.assertEqual(summary["block_crc32"][str(last)],
                         f"{zlib.crc32(device[last * nb.BLK:]) & 0xFFFFFFFF:08x}")
        self.assertEqual(summary["block_sha256"][str(last)],
                         hashlib.sha256(device[last * nb.BLK:]).hexdigest())
        self.assertNotIn(nb.REMOTE, cam.files)
        self.assertIn(nb.cleanup_command(), cam.commands)
        self.assertTrue(summary["cleanup"]["ok"])
        gate = summary["preflight"]["live_identity_gate"]
        self.assertIs(gate["only_senser_accepted"], True)
        self.assertIsNone(gate["driver_rebind_callback"])
        self.assertEqual(_fake_host_modules.open_calls, ["_FakeSenserCamera"])

    def test_fake_camera_smoke_md5_change_fails_and_cleans_helper(self):
        cam = _FakeSenserCamera(_image_bytes())
        cam.mutate_after_first_md5 = True
        D, R = _fake_host_modules()
        _fake_host_modules.current_camera = cam
        with mock.patch.dict(sys.modules, {"deploy_ram": D, "r3a_inject": R}):
            with self.assertRaisesRegex(nb.BackupError, "device changed during smoke read"):
                nb.smoke_from_camera(confirm_a7r3a=True)
        self.assertEqual(cam.blocks_run, [0, nb.DEV_BLOCKS - 1])
        self.assertNotIn(nb.REMOTE, cam.files)
        self.assertIn(nb.cleanup_command(), cam.commands)

    def test_fake_camera_cleanup_rc_failure_aborts_backup_without_image(self):
        cam = _FakeSenserCamera(_image_bytes())
        cam.cleanup_rc = 1
        out = self.root / "fake_bad_cleanup"
        with self.assertRaisesRegex(nb.BackupError, "cleanup"):
            self._run(cam, "fake_bad_cleanup")
        self.assertFalse(out.exists())
        self.assertIn(nb.REMOTE, cam.files)  # fake rm reported failure and left it in place
        self.assertEqual(cam.run_count, nb.DEV_BLOCKS)
        self.assertIn(nb.cleanup_command(), cam.commands)


class _FakeTtyShell:
    """Fake Service terminal for the real host/ram_loader/terminal_shell.shell_command.

    - accumulates the 48-byte shell_command writes until a newline;
    - echoes the raw command line (quote-split markers must NOT match);
    - answers the split start/end echo commands and the helper command;
    - emits CRLF and returns output in <=64-byte readTerminal chunks.
    """

    def __init__(self, device: bytes, read_chunk: int = 64):
        self.device = bytearray(device)
        self.read_chunk = read_chunk
        self._in = bytearray()
        self._out = bytearray()
        self.write_chunk_sizes = []
        self.read_chunk_sizes = []
        self.echoed_lines = []

    def _emit(self, text: str):
        self._out += text.replace("\r\n", "\n").replace("\n", "\r\n").encode("utf-8")

    def writeTerminal(self, payload: bytes):
        self.write_chunk_sizes.append(len(payload))
        self._in += payload
        while b"\n" in self._in:
            pos = self._in.index(b"\n")
            line = bytes(self._in[:pos]).decode("utf-8")
            del self._in[:pos + 1]
            self._handle_line(line)

    def _handle_line(self, line: str):
        self.echoed_lines.append(line)
        self._emit(line + "\n")  # raw tty echo, including quote-split markers
        m = re.fullmatch(r'echo "([^"]*)""([^"]*)"; (.*); echo "([^"]*)""([^"]*)"', line)
        if not m:
            raise AssertionError(f"unexpected shell_command wire line: {line!r}")
        start_tag = m.group(1) + m.group(2)
        body = m.group(3)
        end_tag = m.group(4) + m.group(5)
        self._emit(start_tag + "\n")
        self._out += self._run(body).replace("\r\n", "\n").replace("\n", "\r\n").encode("utf-8")
        self._emit(end_tag + "\n")

    def _run(self, body: str) -> str:
        if body.startswith(nb.REMOTE + " "):
            blk = int(body.rsplit(" ", 1)[1])
            data = bytes(self.device[blk * nb.BLK:(blk + 1) * nb.BLK])
            return nb.format_block(blk, data)
        raise AssertionError(f"unexpected command body: {body!r}")

    def readTerminal(self) -> bytes:
        if not self._out:
            return b""
        n = min(self.read_chunk, len(self._out))
        chunk = bytes(self._out[:n])
        del self._out[:n]
        self.read_chunk_sizes.append(n)
        return chunk


class RealTerminalShellIntegrationTests(unittest.TestCase):
    def test_real_shell_command_echo_crlf_and_64byte_reads_then_parse_block(self):
        host = str(ROOT / "host")
        if host not in sys.path:
            sys.path.insert(0, host)
        from ram_loader.terminal_shell import shell_command

        device = _image_bytes()
        tty = _FakeTtyShell(device, read_chunk=64)
        for blk in (0, nb.DEV_BLOCKS - 1):
            text = shell_command(tty, f"{nb.REMOTE} {blk}", timeout=5)
            self.assertEqual(nb.parse_block(text, blk), device[blk * nb.BLK:(blk + 1) * nb.BLK])
            self.assertNotIn("__A7B_", text)
            self.assertNotIn("__A7E_", text)
            self.assertNotIn("\r", text)
        self.assertTrue(any(f"{nb.REMOTE} 0" in line for line in tty.echoed_lines))
        self.assertGreaterEqual(max(tty.write_chunk_sizes), 48)
        self.assertLessEqual(max(tty.write_chunk_sizes), 48)
        self.assertEqual(max(tty.read_chunk_sizes), 64)


if __name__ == "__main__":
    unittest.main()
