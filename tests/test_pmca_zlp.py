from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VENDOR_DIR = ROOT / "host" / "vendor"
if str(VENDOR_DIR) not in sys.path:
    sys.path.insert(0, str(VENDOR_DIR))

from pmca.usb.sony import SonySenserDevice  # noqa: E402


class _FakeBulkEndpoint:
    """Scripted driver double; it never opens or talks to a USB device."""

    def __init__(self, script, product_id=0x0336):
        self.script = list(script)
        self.product_id = product_id
        self._pending = bytearray()
        self.read_calls = []
        self.write_calls = []

    def reset(self):
        pass

    def getId(self):
        return 0x054C, self.product_id

    def read(self, length, ep=0, timeout=None):
        self.read_calls.append(length)
        if not self._pending:
            if not self.script:
                raise AssertionError("unexpected bulk read")
            item = self.script.pop(0)
            if isinstance(item, BaseException):
                raise item
            if not item:
                # A zero-length bulk read, i.e. a ZLP on the wire.
                return b""
            self._pending.extend(item)
        data = bytes(self._pending[:length])
        del self._pending[:length]
        return data

    def write(self, data, ep=0, timeout=None):
        self.write_calls.append(bytes(data))
        return len(data)


def _header(size, sequence=1, response=0):
    return SonySenserDevice.SenserPacketHeader.pack(
        size=size,
        pFunc=0x1234,
        sequence=sequence,
        version=0,
        miconType=0,
        offsetType=0,
        response=response,
    )


class SonySenserZlpTests(unittest.TestCase):
    def test_first_empty_read_is_retried_then_succeeds(self):
        # Service mode reads a 12-byte header; other Senser modes read SenserMinSize.
        for product_id, header_read_size, payload_size in (
            (0x0336, 12, 32),
            (0x02A9, 0x200, 500),
        ):
            with self.subTest(product_id=hex(product_id)):
                payload = bytes([0xA5]) * payload_size
                script = [b"", _header(len(payload)) + payload]
                endpoint = _FakeBulkEndpoint(script, product_id=product_id)
                device = SonySenserDevice(endpoint)

                response, data = device.sendSenserPacket(0x1234, b"request")

                self.assertEqual(response, 0)
                self.assertEqual(data, payload)
                self.assertEqual(endpoint.read_calls[:2], [header_read_size] * 2)
                self.assertEqual(endpoint.read_calls.count(header_read_size), 2)
                self.assertEqual(device._sequence, 2)

    def test_eight_empty_retries_are_allowed(self):
        payload = b"ok"
        script = [b""] * 8 + [_header(len(payload)) + payload]
        endpoint = _FakeBulkEndpoint(script)
        device = SonySenserDevice(endpoint)

        response, data = device.sendSenserPacket(0x1234, b"request")

        self.assertEqual((response, data), (0, payload))
        self.assertEqual(endpoint.read_calls, [12] * 9 + [len(payload)])

    def test_empty_reads_are_bounded_and_keep_original_error(self):
        # Empty read -> header None -> AttributeError, exactly as before the fix.
        script = [b""] * 9 + [_header(2) + b"ok"]
        endpoint = _FakeBulkEndpoint(script)
        device = SonySenserDevice(endpoint)

        with self.assertRaises(AttributeError):
            device.sendSenserPacket(0x1234, b"request")

        self.assertEqual(endpoint.read_calls, [12] * 9)
        self.assertEqual(len(endpoint.script), 1)
        self.assertEqual(device._sequence, 1)

    def test_non_empty_read_has_no_extra_calls(self):
        payload = b"answer"
        endpoint = _FakeBulkEndpoint([_header(len(payload)) + payload])
        device = SonySenserDevice(endpoint)

        response, data = device.sendSenserPacket(0x1234, b"request")

        self.assertEqual((response, data), (0, payload))
        self.assertEqual(endpoint.read_calls, [12, len(payload)])

    def test_real_short_header_is_not_retried(self):
        endpoint = _FakeBulkEndpoint([_header(4)[:5], _header(4) + b"data"])
        device = SonySenserDevice(endpoint)

        with self.assertRaises(AttributeError):
            device.sendSenserPacket(0x1234, b"request")

        self.assertEqual(endpoint.read_calls, [12])
        self.assertEqual(len(endpoint.script), 1)

    def test_short_header_after_empty_is_not_retried(self):
        endpoint = _FakeBulkEndpoint([b"", _header(4)[:5], _header(4) + b"data"])
        device = SonySenserDevice(endpoint)

        with self.assertRaises(AttributeError):
            device.sendSenserPacket(0x1234, b"request")

        self.assertEqual(endpoint.read_calls, [12, 12])
        self.assertEqual(len(endpoint.script), 1)

    def test_read_exceptions_propagate_unchanged(self):
        class _ReadFailure(Exception):
            pass

        for label, script, expected_calls in (
            ("first read", None, [12]),
            ("retry read", [b""], [12, 12]),
        ):
            with self.subTest(label):
                failure = _ReadFailure("bulk read failed")
                endpoint = _FakeBulkEndpoint((script or []) + [failure])
                device = SonySenserDevice(endpoint)

                with self.assertRaises(_ReadFailure) as caught:
                    device.sendSenserPacket(0x1234, b"request")

                self.assertIs(caught.exception, failure)
                self.assertEqual(endpoint.read_calls, expected_calls)
                self.assertEqual(device._sequence, 1)


if __name__ == "__main__":
    unittest.main()
