#!/usr/bin/env python3
"""Host-only tests for the gated DIV app flash helper (no hardware)."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import div_backup  # noqa: E402
import div_flash  # noqa: E402


class FlashHelperTest(unittest.TestCase):
    def test_validate_app_good(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "firmware.bin"
            with p.open("wb") as f:
                f.write(b"\xe9" + b"\x00" * 1023)
            self.assertEqual(div_flash.validate_app(p), 1024)

    def test_validate_app_rejects_magic_and_size(self):
        with tempfile.TemporaryDirectory() as td:
            bad = Path(td) / "bad.bin"
            bad.write_bytes(b"\x00" * 16)
            with self.assertRaises(SystemExit):
                div_flash.validate_app(bad)
            big = Path(td) / "big.bin"
            with big.open("wb") as f:
                f.write(b"\xe9")
                f.truncate(div_flash.APP_SLOT + 1)
            with self.assertRaises(SystemExit):
                div_flash.validate_app(big)

    def test_verify_backup_and_commands(self):
        with tempfile.TemporaryDirectory() as td:
            img = Path(td) / "backup.bin"
            with img.open("wb") as f:
                f.truncate(div_backup.FLASH_SIZE)
            digest = div_flash.sha256_file(img)
            img.with_suffix(img.suffix + ".sha256").write_text(f"{digest}  {img.name}\n")
            self.assertEqual(div_flash.verify_backup(img), digest)
            app = Path(td) / "app.bin"
            app.write_bytes(b"\xe9")
            cmds = div_flash.commands("/dev/ttyUSB0", 921600, app)
            self.assertIn("0x10000", cmds[0])
            self.assertIn("0xe000", cmds[1])
            self.assertIn("0x10000", cmds[2])
            img.with_suffix(img.suffix + ".sha256").write_text("0" * 64 + "  x\n")
            with self.assertRaises(SystemExit):
                div_flash.verify_backup(img)


if __name__ == "__main__":
    unittest.main(verbosity=2)
