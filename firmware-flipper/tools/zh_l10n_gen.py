#!/usr/bin/env python3
"""Generate the ESP32-DIV Flipper32 Chinese localization tables.

Single source of truth: localization/zh_CN/zh-CN.tsv
  - one entry per line:  English UI string <TAB> Simplified Chinese string
  - escapes: \\n, \\t, \\r, \\\\ ; lines starting with # are comments
  - multi-line entries also contribute one entry per line, because the Flipper
    text elements split strings on '\\n' before drawing them

Generated files (under overlay/components/gui, copied by apply.sh):
  - zh_strings.c : sorted FNV-1a 64 lookup table + NUL-terminated Chinese pool
  - zh_font.c    : u8g2 font subset containing ASCII + every non-ASCII char
                   used in the translations (const, lives in flash)
  - localization/zh_CN/zh_font_chars.txt : glyph report checked by host tests
"""

from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

FNV_OFFSET_BASIS = 14695981039346656037
FNV_PRIME = 1099511628211
MASK64 = (1 << 64) - 1

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_TSV = ROOT / "localization" / "zh_CN" / "zh-CN.tsv"
DEFAULT_GUI_DIR = ROOT / "overlay" / "components" / "gui"
DEFAULT_CHARS_FILE = ROOT / "localization" / "zh_CN" / "zh_font_chars.txt"


def fnv1a64(data: bytes) -> int:
    value = FNV_OFFSET_BASIS
    for byte in data:
        value ^= byte
        value = (value * FNV_PRIME) & MASK64
    return value


def unescape(text: str) -> str:
    result: list[str] = []
    i = 0
    escapes = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", "e": "\x1b"}
    while i < len(text):
        ch = text[i]
        if ch == "\\" and i + 1 < len(text):
            nxt = text[i + 1]
            if nxt not in escapes:
                raise ValueError(f"unsupported escape \\{nxt}")
            result.append(escapes[nxt])
            i += 2
            continue
        result.append(ch)
        i += 1
    return "".join(result)


def parse_tsv(path: Path) -> list[tuple[str, str]]:
    entries: dict[str, str] = {}
    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not raw.strip() or raw.lstrip().startswith("#"):
            continue
        if "\t" not in raw:
            raise ValueError(f"{path}:{lineno}: expected <English><TAB><Chinese>")
        key_raw, value_raw = raw.split("\t", 1)
        key = unescape(key_raw)
        value = unescape(value_raw)
        if not key or not value:
            raise ValueError(f"{path}:{lineno}: empty key or value")
        if not any(ord(ch) > 127 for ch in value):
            raise ValueError(f"{path}:{lineno}: value has no non-ASCII text: {value!r}")
        if key in entries:
            raise ValueError(f"{path}:{lineno}: duplicate key: {key!r}")
        entries[key] = value

    ordered = list(entries.items())
    # Text elements draw multi-line strings line by line; add line-level entries
    # so both the whole string and each individual line hit the table.
    expanded = dict(entries)
    explicit = set(entries)
    for key, value in ordered:
        if "\n" not in key:
            continue
        key_lines = key.split("\n")
        value_lines = value.split("\n")
        if len(key_lines) != len(value_lines):
            raise ValueError(
                f"key/value line count mismatch:\n  {key!r}\n  {value!r}"
            )
        for key_line, value_line in zip(key_lines, value_lines):
            if not key_line:
                continue
            if not value_line or not any(ord(ch) > 127 for ch in value_line):
                continue
            if key_line in explicit:
                # An explicit single-line entry always wins.
                continue
            existing = expanded.get(key_line)
            if existing is None:
                expanded[key_line] = value_line
            elif existing != value_line:
                # Two multi-line entries want the same line translated
                # differently; leave that line to the whole-string entry.
                continue

    result = list(expanded.items())
    by_hash: dict[int, str] = {}
    for key, _ in result:
        digest = fnv1a64(key.encode("utf-8"))
        other = by_hash.get(digest)
        if other is not None:
            raise ValueError(f"FNV-1a 64 collision: {other!r} and {key!r}")
        by_hash[digest] = key
    return result


def c_string(text: str) -> str:
    out = ['"']
    for ch in text:
        code = ord(ch)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\t":
            out.append("\\t")
        elif ch == "\r":
            out.append("\\r")
        elif code < 32 or code == 127:
            out.append(f"\\{code:03o}")
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def generate_strings_c(entries: list[tuple[str, str]]) -> str:
    pool = bytearray()
    offsets: list[tuple[int, int]] = []
    for key, value in entries:
        digest = fnv1a64(key.encode("utf-8"))
        offsets.append((digest, len(pool)))
        pool += value.encode("utf-8") + b"\0"
    offsets.sort(key=lambda item: item[0])

    lines = [
        "/* Generated by tools/zh_l10n_gen.py from localization/zh_CN/zh-CN.tsv.",
        " * Do not edit by hand. */",
        '#include "zh_i18n.h"',
        "",
        f"/* {len(entries)} entries */",
    ]
    if entries:
        lines.append("const char zh_lookup_pool[] =")
        for _, value in entries:
            # Adjacent C string literals concatenate; keep the NUL terminator
            # of every pool entry explicitly inside its own literal.
            lines.append(f"    {c_string(value)[:-1]}\\0\"")
        lines[-1] += ";"
        lines.append("")
        lines.append("/* Sorted by FNV-1a 64 hash of the English key. */")
        lines.append("const ZhLookupEntry zh_lookup_entries[] = {")
        for digest, offset in offsets:
            lines.append(f"    {{0x{digest:016x}ULL, {offset}}},")
        lines.append("};")
        lines.append(f"const uint32_t zh_lookup_count = {len(entries)};")
    else:
        lines.append('const char zh_lookup_pool[] = "";')
        lines.append("const ZhLookupEntry zh_lookup_entries[] = {{0, 0}};")
        lines.append("const uint32_t zh_lookup_count = 0;")
    lines.append("")
    return "\n".join(lines)


def collect_font_chars(entries: list[tuple[str, str]], extra: str = "") -> list[str]:
    chars: set[str] = set()
    for _, value in entries:
        for ch in value:
            if ord(ch) > 127:
                chars.add(ch)
    for ch in extra:
        if ord(ch) > 127:
            chars.add(ch)
    return sorted(chars, key=ord)


def render_font_chars_report(chars: list[str]) -> str:
    lines = [f"count={len(chars)}", "".join(chars), ""]
    lines.extend(f"U+{ord(ch):04X} {ch}" for ch in chars)
    return "\n".join(lines) + "\n"


def parse_font_chars_report(text: str) -> list[str]:
    lines = text.splitlines()
    if len(lines) < 2 or not lines[0].startswith("count="):
        raise ValueError("malformed font chars report")
    return list(lines[1])


def generate_font_c(
    entries: list[tuple[str, str]],
    bdf: Path,
    bdfconv: Path,
    chars_file: Path | None,
) -> str:
    chars = collect_font_chars(entries)
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)
        map_file = tmp_dir / "primary_zh.map"
        map_lines = ["32-128,"]
        map_lines.extend(f"${ord(ch):04X}," for ch in chars)
        map_file.write_text("\n".join(map_lines) + "\n", encoding="utf-8")
        out_file = tmp_dir / "primary_zh.c"
        subprocess.run(
            [
                str(bdfconv),
                str(bdf),
                "-b",
                "0",
                "-f",
                "1",
                "-M",
                str(map_file),
                "-n",
                "primary_zh",
                "-o",
                str(out_file),
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        body = out_file.read_text(encoding="utf-8")
    if chars_file is not None:
        chars_file.write_text(render_font_chars_report(chars), encoding="utf-8")
    return (
        "/* Generated by tools/zh_l10n_gen.py --font from the Fusion Pixel font.\n"
        " * Font: Fusion Pixel 10px proportional (SIL OFL 1.1), see\n"
        " * localization/zh_CN/OFL-FusionPixel.txt. Do not edit by hand. */\n"
        "#include <stdint.h>\n"
        "#include <u8g2.h>\n\n" + body
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tsv", type=Path, default=DEFAULT_TSV)
    parser.add_argument("--gui-dir", type=Path, default=DEFAULT_GUI_DIR)
    parser.add_argument("--chars-file", type=Path, default=DEFAULT_CHARS_FILE)
    parser.add_argument("--check", action="store_true", help="verify generated files")
    parser.add_argument("--font", action="store_true", help="regenerate zh_font.c")
    parser.add_argument("--bdf", type=Path, help="Fusion Pixel BDF source")
    parser.add_argument("--bdfconv", type=Path, help="bdfconv host binary")
    args = parser.parse_args()

    entries = parse_tsv(args.tsv)
    strings_c = generate_strings_c(entries)
    strings_path = args.gui_dir / "zh_strings.c"
    font_path = args.gui_dir / "zh_font.c"

    if args.check:
        errors = []
        if not strings_path.is_file() or strings_path.read_text(encoding="utf-8") != strings_c:
            errors.append(f"{strings_path} is out of date; run tools/zh_l10n_gen.py")
        if not font_path.is_file() or font_path.stat().st_size == 0:
            errors.append(f"{font_path} is missing or empty")
        if not args.chars_file.is_file():
            errors.append(f"{args.chars_file} is missing")
        else:
            report = parse_font_chars_report(args.chars_file.read_text(encoding="utf-8"))
            expected = collect_font_chars(entries)
            missing = [ch for ch in expected if ch not in report]
            extra = [ch for ch in report if ch not in expected]
            if missing:
                errors.append(
                    f"zh_font.c is missing glyphs for: {''.join(missing)!r}; "
                    "rerun with --font"
                )
            elif extra:
                errors.append(
                    f"zh_font_chars.txt has stale glyphs: {''.join(extra)!r}; "
                    "rerun with --font"
                )
        if errors:
            for error in errors:
                print(f"ERROR: {error}", file=sys.stderr)
            return 1
        print(f"zh l10n OK: {len(entries)} entries")
        return 0

    args.gui_dir.mkdir(parents=True, exist_ok=True)
    strings_path.write_text(strings_c, encoding="utf-8", newline="\n")
    print(f"wrote {strings_path} ({len(entries)} entries)")

    if args.font:
        if not args.bdf or not args.bdfconv:
            print("ERROR: --font requires --bdf and --bdfconv", file=sys.stderr)
            return 2
        font_c = generate_font_c(entries, args.bdf, args.bdfconv, args.chars_file)
        font_path.write_text(font_c, encoding="utf-8", newline="\n")
        chars = collect_font_chars(entries)
        print(f"wrote {font_path} ({len(chars)} non-ASCII glyphs)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
