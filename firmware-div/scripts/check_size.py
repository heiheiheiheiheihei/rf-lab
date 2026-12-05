#!/usr/bin/env python3
"""Fail if the DIV app image exceeds 70% of the app partition.

R2 budget rule (docs/02-plan.md): keep the OTA slot well below full so a later
UI/BLE build cannot silently brick an OTA. The 8 MB table's app slot is 0x330000.
"""
import argparse
import sys
from pathlib import Path

DEFAULT_LIMIT = 0.70
APP0 = 0x330000
PROJECT = Path(__file__).resolve().parent.parent


def app_slot_size(partitions: Path) -> int:
    for line in partitions.read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = [p.strip() for p in line.split(",")]
        if len(parts) == 5 and parts[0] == "app0":
            return int(parts[4], 0)
    raise SystemExit(f"app0 not found in {partitions}")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", default=str(PROJECT / ".pio/build/div/firmware.bin"))
    ap.add_argument("--partitions", default=str(PROJECT / "partitions-div.csv"))
    ap.add_argument("--limit", type=float, default=DEFAULT_LIMIT)
    args = ap.parse_args()

    slot = app_slot_size(Path(args.partitions))
    if slot != APP0:
        raise SystemExit(f"unexpected app0 size 0x{slot:x}, expected 0x{APP0:x}")
    size = Path(args.bin).stat().st_size
    pct = size / slot * 100.0
    print(f"app: {size:,} B / {slot:,} B = {pct:.1f}% (limit {args.limit*100:.0f}%)")
    if pct > args.limit * 100.0:
        print(f"FAIL: app image exceeds {args.limit*100:.0f}% of slot", file=sys.stderr)
        return 1
    print("OK: within budget")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
