import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_ui_tokens import rgb565  # noqa: E402


class TokenTest(unittest.TestCase):
    def test_rgb565_known(self):
        self.assertEqual(rgb565("ffb000"), 0xFD80)
        self.assertEqual(rgb565("9bf05c"), 0x9F8B)
        self.assertEqual(rgb565("ff5d50"), 0xFAEA)

    def test_rgb565_black(self):
        self.assertEqual(rgb565("000000"), 0x0000)


if __name__ == "__main__":
    unittest.main(verbosity=2)
