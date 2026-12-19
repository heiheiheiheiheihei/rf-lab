#!/usr/bin/env python3
"""Host-only tests for firmware-flipper/flash_div.py (no hardware, no esptool calls)."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

import flash_div as fd  # noqa: E402

TYPE_BY_NAME = {"app": 0, "data": 1}
SUB_BY_NAME = {"ota": 0x00, "phy": 0x01, "nvs": 0x02, "coredump": 0x03,
               "ota_0": 0x10, "ota_1": 0x11, "spiffs": 0x82}


def make_table(rows) -> bytes:
    out = bytearray(fd.PART_SIZE)
    for i, (name, typ, sub, off, size) in enumerate(rows):
        e = bytearray(32)
        e[0:2] = b"\xaa\x50"
        e[2] = TYPE_BY_NAME[typ]
        e[3] = SUB_BY_NAME[sub]
        struct.pack_into("<II", e, 4, off, size)
        n = name.encode("ascii")[:16]
        e[12:12 + len(n)] = n
        out[i * 32:(i + 1) * 32] = e
    return bytes(out)


FLIPPER_ROWS = [
    ("nvs", "data", "nvs", 0x9000, 0x6000),
    ("phy_init", "data", "phy", 0xF000, 0x1000),
    ("ota_0", "app", "ota_0", 0x10000, 0x5F0000),
    ("ota_1", "app", "ota_1", 0x600000, 0x5F0000),
    ("otadata", "data", "ota", 0xBF0000, 0x2000),
    ("coredump", "data", "coredump", 0xBF2000, 0x20000),
    ("u2fkeys", "data", "nvs", 0xC12000, 0x4000),
]


class TableTests(unittest.TestCase):
    def test_parse_and_identify_div_8mb(self):
        rows = fd.parse_table(make_table(fd.DIV_8MB_TABLE))
        self.assertEqual(rows, fd.DIV_8MB_TABLE)
        self.assertEqual(fd.identify_table(rows), "div-8mb")

    def test_parse_and_identify_flipper_16mb(self):
        rows = fd.parse_table(make_table(FLIPPER_ROWS))
        self.assertTrue(fd.check_flipper_table(rows))
        self.assertEqual(fd.identify_table(rows), "flipper-16mb-ota")

    def test_wrong_table_rejected(self):
        no_otadata = [r for r in FLIPPER_ROWS if r[0] != "otadata"]
        rows = fd.parse_table(make_table(no_otadata))
        self.assertFalse(fd.check_flipper_table(rows))
        bad = list(FLIPPER_ROWS)
        bad[2] = ("ota_0", "app", "ota_0", 0x10000, 0x330000)  # old small slot
        self.assertFalse(fd.check_flipper_table(fd.parse_table(make_table(bad))))
        self.assertIsNone(fd.identify_table(fd.parse_table(make_table(bad))))


class FileValidationTests(unittest.TestCase):
    def test_validate_app(self):
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            good = d / "app.bin"
            good.write_bytes(b"\xe9" + b"\0" * 100)
            self.assertEqual(fd.validate_app(good), 101)

            bad_magic = d / "bad.bin"
            bad_magic.write_bytes(b"\x00" + b"\0" * 100)
            with self.assertRaises(SystemExit):
                fd.validate_app(bad_magic)

            empty = d / "empty.bin"
            empty.write_bytes(b"")
            with self.assertRaises(SystemExit):
                fd.validate_app(empty)

            huge = d / "huge.bin"
            huge.write_bytes(b"\xe9")
            huge.chmod(0o644)
            # sparse file just over the ota_0 slot
            with huge.open("r+b") as f:
                f.truncate(fd.OTA0_SIZE + 1)
            with self.assertRaises(SystemExit):
                fd.validate_app(huge)

    def test_validate_bootloader_and_table(self):
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            bl = d / "bootloader.bin"
            bl.write_bytes(b"\xe9" + b"\0" * 1000)
            self.assertEqual(fd.validate_bootloader(bl), 1001)

            table = d / "partition-table.bin"
            table.write_bytes(make_table(FLIPPER_ROWS))
            self.assertTrue(fd.check_flipper_table(fd.validate_partition_table(table)))

            table.write_bytes(make_table(fd.DIV_8MB_TABLE))
            with self.assertRaises(SystemExit):
                fd.validate_partition_table(table)

    def test_verify_backup_sha(self):
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            img = d / "orig.bin"
            # sparse 16 MiB file is fine for hashing
            with img.open("wb") as f:
                f.truncate(fd.FLASH_SIZE)
            digest = fd.sha256_file(img)
            img.with_suffix(".bin.sha256").write_text(f"{digest}  orig.bin\n")
            self.assertEqual(fd.verify_backup(img), digest)

            img.with_suffix(".bin.sha256").write_text("0" * 64 + "  orig.bin\n")
            with self.assertRaises(SystemExit):
                fd.verify_backup(img)


class CommandTests(unittest.TestCase):
    def test_flash_commands_order_and_offsets(self):
        cmds = fd.flash_commands("/dev/ttyUSB0", 460800,
                                 Path("bl.bin"), Path("pt.bin"), Path("app.bin"))
        self.assertEqual(len(cmds), 3)
        w = cmds[0]
        self.assertEqual(w[4], "write_flash")
        self.assertEqual(w[5:], ["0x0", "bl.bin", "0x8000", "pt.bin", "0x10000", "app.bin"])
        self.assertEqual(cmds[1][4:], ["erase_region", "0xbf0000", "0x2000"])
        self.assertEqual(cmds[2][4:], ["verify_flash", "0x10000", "app.bin"])

    def test_flash_commands_with_ota_data(self):
        cmds = fd.flash_commands("/dev/ttyUSB0", 460800,
                                 Path("bl.bin"), Path("pt.bin"), Path("app.bin"),
                                 Path("ota.bin"))
        self.assertEqual(len(cmds), 2)
        self.assertEqual(cmds[0][4:], ["write_flash",
                                       "0x0", "bl.bin", "0x8000", "pt.bin",
                                       "0x10000", "app.bin",
                                       "0xbf0000", "ota.bin"])
        self.assertEqual(cmds[1][4:], ["verify_flash", "0x10000", "app.bin"])

    def test_partition_table_accepts_idf_3k_and_4k(self):
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            table = d / "partition-table.bin"
            blob = make_table(FLIPPER_ROWS)
            table.write_bytes(blob[:0xC00])  # IDF 5.4 default 3 KiB table
            self.assertTrue(fd.check_flipper_table(fd.validate_partition_table(table)))
            table.write_bytes(blob[:0x1000])
            self.assertTrue(fd.check_flipper_table(fd.validate_partition_table(table)))

    def test_dry_run_full_flash_requires_all_inputs(self):
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            bl = d / "bl.bin"; bl.write_bytes(b"\xe9" + b"\0" * 100)
            pt = d / "pt.bin"; pt.write_bytes(make_table(FLIPPER_ROWS))
            app = d / "app.bin"; app.write_bytes(b"\xe9" + b"\0" * 100)
            backup = d / "orig.bin"
            with backup.open("wb") as f:
                f.truncate(fd.FLASH_SIZE)
            backup.with_suffix(".bin.sha256").write_text(
                f"{fd.sha256_file(backup)}  orig.bin\n")
            # dry run must not invoke esptool
            fd.flash_full("/dev/ttyUSB0", 460800, bl, pt, app, backup, dry_run=True)

            # missing sidecar must refuse
            backup.with_suffix(".bin.sha256").unlink()
            with self.assertRaises(SystemExit):
                fd.flash_full("/dev/ttyUSB0", 460800, bl, pt, app, backup, dry_run=True)


if __name__ == "__main__":
    unittest.main()
