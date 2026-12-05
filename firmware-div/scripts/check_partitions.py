#!/usr/bin/env python3
"""Validate firmware-div/partitions-div.csv against the ESP32-DIV V2 8 MB layout.

Measured 2026-12-05 from the device's 0x8000 partition table:
  nvs 0x9000/0x5000, otadata 0xE000/0x2000,
  app0 0x10000/0x330000, app1 0x340000/0x330000,
  spiffs 0x670000/0x180000, coredump 0x7F0000/0x10000.
"""
import csv
import sys
from pathlib import Path

EXPECTED = [
    ("nvs", "data", "nvs", 0x9000, 0x5000),
    ("otadata", "data", "ota", 0xE000, 0x2000),
    ("app0", "app", "ota_0", 0x10000, 0x330000),
    ("app1", "app", "ota_1", 0x340000, 0x330000),
    ("spiffs", "data", "spiffs", 0x670000, 0x180000),
    ("coredump", "data", "coredump", 0x7F0000, 0x10000),
]


def parse(path: Path):
    rows = []
    with path.open(newline="") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            parts = [p.strip() for p in line.split(",")]
            if len(parts) != 5:
                raise ValueError(f"bad row: {raw!r}")
            name, typ, subtype, off, size = parts
            rows.append((name, typ, subtype, int(off, 0), int(size, 0)))
    return rows


def main(path: str) -> int:
    p = Path(path)
    rows = parse(p)
    if rows != EXPECTED:
        print("DIV partition table mismatch", file=sys.stderr)
        print(f"  expected: {EXPECTED}", file=sys.stderr)
        print(f"  actual:   {rows}", file=sys.stderr)
        return 1
    # Overlap / order check (the expected table is already ordered).
    end = 0
    for name, _typ, _sub, off, size in rows:
        if off < end:
            print(f"overlap at {name}: 0x{off:x} < 0x{end:x}", file=sys.stderr)
            return 1
        end = off + size
    if end > 0x800000:
        print(f"table exceeds 8 MB: 0x{end:x}", file=sys.stderr)
        return 1
    print(f"OK: DIV 8 MB table, app slots 0x330000, data end 0x{end:x}")
    return 0


if __name__ == "__main__":
    target = sys.argv[1] if len(sys.argv) > 1 else str(Path(__file__).resolve().parent.parent / "partitions-div.csv")
    raise SystemExit(main(target))
