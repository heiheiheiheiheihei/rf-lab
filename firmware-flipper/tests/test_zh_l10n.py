#!/usr/bin/env python3
"""Host tests for the Simplified Chinese localization data and lookup."""

import importlib.util
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
TOOLS = ROOT / "tools"
GUI = ROOT / "overlay" / "components" / "gui"
LOCALIZATION = ROOT / "localization" / "zh_CN"
TSV = LOCALIZATION / "zh-CN.tsv"


def load_generator():
    spec = importlib.util.spec_from_file_location("zh_l10n_gen", TOOLS / "zh_l10n_gen.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class TestZhL10n(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.gen = load_generator()
        cls.entries = cls.gen.parse_tsv(TSV)

    def test_entries_are_valid(self):
        self.assertGreater(len(self.entries), 100)
        seen = set()
        for key, value in self.entries:
            self.assertTrue(key, "empty key")
            self.assertTrue(value, f"empty value for {key!r}")
            self.assertTrue(
                any(ord(ch) > 127 for ch in value),
                f"value has no CJK text: {key!r} -> {value!r}",
            )
            self.assertNotIn(key, seen, f"duplicate key: {key!r}")
            seen.add(key)

    def test_generated_strings_match_tsv(self):
        expected = self.gen.generate_strings_c(self.entries)
        actual = (GUI / "zh_strings.c").read_text(encoding="utf-8")
        self.assertEqual(
            actual,
            expected,
            "overlay/components/gui/zh_strings.c is stale; run tools/zh_l10n_gen.py",
        )

    def test_font_covers_all_translation_glyphs(self):
        font_c = (GUI / "zh_font.c")
        self.assertTrue(font_c.is_file() and font_c.stat().st_size > 0)
        self.assertIn("const uint8_t primary_zh[", font_c.read_text(encoding="utf-8"))
        report = self.gen.parse_font_chars_report(
            (LOCALIZATION / "zh_font_chars.txt").read_text(encoding="utf-8")
        )
        expected = self.gen.collect_font_chars(self.entries)
        self.assertEqual(
            report,
            expected,
            "zh_font.c glyph set is stale; rerun tools/zh_l10n_gen.py --font",
        )

    @unittest.skipUnless(shutil.which("gcc"), "gcc not available")
    def test_c_lookup_table(self):
        gen = self.gen
        cases = [
            (gen.c_string(key), gen.c_string(value)) for key, value in self.entries
        ]
        body = [
            '#include "zh_i18n.h"',
            "#include <stdio.h>",
            "#include <string.h>",
            "int main(void) {",
            "    struct { const char* in; const char* want; } cases[] = {",
        ]
        body.extend(f"        {{{key}, {value}}}," for key, value in cases)
        body.extend(
            [
                "    };",
                "    for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {",
                "        const char* got = zh_translate(cases[i].in);",
                "        if(strcmp(got, cases[i].want) != 0) {",
                '            fprintf(stderr, "case %zu: %s -> %s (want %s)\\n",',
                "                i, cases[i].in, got, cases[i].want);",
                "            return 1;",
                "        }",
                "    }",
                '    if(strcmp(zh_translate("no such ui string"), "no such ui string") != 0)',
                "        return 2;",
                '    if(strcmp(zh_translate("中文原样"), "中文原样") != 0) return 3;',
                "    if(zh_translate(NULL) != NULL) return 4;",
                "    if(!zh_string_has_non_ascii(\"中文\") || zh_string_has_non_ascii(\"ASCII\"))",
                "        return 5;",
                "    return 0;",
                "}",
            ]
        )
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            harness = tmp_dir / "lookup_test.c"
            harness.write_text("\n".join(body) + "\n", encoding="utf-8")
            exe = tmp_dir / "lookup_test"
            subprocess.run(
                [
                    "gcc",
                    "-std=c11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-I",
                    str(GUI),
                    str(GUI / "zh_i18n.c"),
                    str(GUI / "zh_strings.c"),
                    str(harness),
                    "-o",
                    str(exe),
                ],
                check=True,
            )
            result = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
