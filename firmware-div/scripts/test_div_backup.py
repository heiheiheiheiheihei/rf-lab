#!/usr/bin/env python3
"""Host-only tests for the DIV partition parser (no hardware)."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import div_backup  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
DIV_TABLE = ROOT / "docs/evidence/2026-12-05-div-v2/partitions-original.bin"
C3_TABLE = ROOT / "docs/evidence/2026-12-05-div-v2/c3-partitions.bin"


class PartitionParserTest(unittest.TestCase):
    def test_div_8mb_table(self):
        rows = div_backup.parse_table(DIV_TABLE.read_bytes())
        self.assertEqual(rows, div_backup.EXPECTED)

    def test_c3_table_is_not_div(self):
        rows = div_backup.parse_table(C3_TABLE.read_bytes())
        self.assertNotEqual(rows, div_backup.EXPECTED)
        self.assertTrue(any(r[0] == "ota_0" for r in rows), rows)


if __name__ == "__main__":
    unittest.main(verbosity=2)
