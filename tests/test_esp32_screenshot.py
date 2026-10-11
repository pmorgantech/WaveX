"""Accept interleaved console logs without hiding corrupt screenshot data."""

import base64
import pathlib
import sys
import unittest
import zlib
from unittest.mock import patch

SCRIPTS = pathlib.Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
from esp32_screenshot import harvest  # noqa: E402


class HarvestTest(unittest.TestCase):
    rle = b"\x01\x00\xf8\x01\xe0\x07\x01\x1f\x00\x01\xff\xff"
    begin = b"=== WAVEX SCREENSHOT BEGIN w=2 h=2 fmt=rgb565 "
    begin += b"enc=rle+b64 len=12 ==="
    end = f"=== WAVEX SCREENSHOT END crc={zlib.crc32(rle):08x} ===".encode()
    encoded = base64.b64encode(rle)

    def capture(self, lines):
        # After the supplied lines, advance beyond the timeout immediately.
        clock = [0] * (len(lines) + 1) + [2]
        with patch("esp32_screenshot.time.time", side_effect=clock):
            with patch("esp32_screenshot.time.sleep"):
                return harvest(iter(lines).__next__, timeout_s=1)

    def test_harvest_accepts_valid_frame_after_console_output(self):
        lines = [b"booting", self.begin, self.encoded, self.end]

        self.assertEqual(self.capture(lines), (2, 2, self.rle))

    def test_harvest_skips_complete_idf_logs_between_payload_lines(self):
        status = (
            b"I (4501931) WaveXApplication: System status - Loop: 4500, "
            b"Free heap: 20547088 bytes"
        )
        for level in b"EWIDV":
            with self.subTest(level=chr(level)):
                log = bytes([level]) + status[1:]
                lines = [
                    self.begin,
                    log,
                    self.encoded[:8],
                    log,
                    self.encoded[8:],
                    log,
                    self.end,
                ]

                self.assertEqual(self.capture(lines), (2, 2, self.rle))

    def test_harvest_accepts_crlf_and_temporary_empty_reads(self):
        lines = [self.begin, None, self.encoded, self.end]
        lines = [line + b"\r\n" if line else line for line in lines]

        self.assertEqual(self.capture(lines), (2, 2, self.rle))

    def test_harvest_rejects_invalid_base64_and_padding(self):
        for payload in (
            b"@" + self.encoded[1:],
            b" " + self.encoded[1:],
            b"AA==" + self.encoded[4:],
            self.encoded[:-1],
        ):
            with self.subTest(payload=payload):
                with self.assertRaisesRegex(SystemExit, "invalid.*base64"):
                    self.capture([self.begin, payload, self.end])

    def test_harvest_rejects_unrecognized_or_partial_log_records(self):
        for log in (
            b"other console output",
            b"I (4501931) WaveXApplication",  # missing the complete prefix
            b"xI (4501931) WaveXApplication: status",
            b"I (bad) WaveXApplication: status",
        ):
            with self.subTest(log=log):
                with self.assertRaises(SystemExit):
                    self.capture([self.begin, self.encoded, log, self.end])

    def test_harvest_rejects_payload_beyond_declared_length_before_end(self):
        with self.assertRaisesRegex(SystemExit, "exceeds declared length"):
            self.capture([self.begin, self.encoded, b"AAAA"])

    def test_harvest_rejects_decoded_length_mismatch(self):
        payload = base64.b64encode(self.rle[:-1])

        with self.assertRaisesRegex(SystemExit, "length mismatch"):
            self.capture([self.begin, payload, self.end])

    def test_harvest_rejects_crc_mismatch(self):
        payload = base64.b64encode(b"\x02" + self.rle[1:])

        with self.assertRaisesRegex(SystemExit, "crc mismatch"):
            self.capture([self.begin, payload, self.end])

    def test_harvest_rejects_nested_frame(self):
        with self.assertRaisesRegex(SystemExit, "nested screenshot BEGIN"):
            self.capture([self.begin, self.encoded, self.begin, self.end])

    def test_harvest_rejects_firmware_error_before_or_during_frame(self):
        error = b"=== WAVEX SCREENSHOT ERROR rle-alloc ==="
        for lines in ([error], [self.begin, error]):
            with self.subTest(lines=lines):
                with self.assertRaisesRegex(SystemExit, "error: rle-alloc"):
                    self.capture(lines)

    def test_harvest_times_out_without_a_complete_frame(self):
        for lines in ([], [self.end], [self.begin, self.encoded]):
            with self.subTest(lines=lines):
                with self.assertRaisesRegex(SystemExit, "timed out"):
                    self.capture(lines)


if __name__ == "__main__":
    unittest.main()
