#!/usr/bin/env python3
"""Host-side validation of the R3 DIV tool registry (no device)."""
import json
import sys
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
REG = HERE / "tools.json"
CATS = {"wifi": 11, "ble": 9, "nrf": 6, "subghz": 5, "ir": 3, "rfid": 8, "gps": 2, "sys": 5}
CAPS = {"wifi", "ble", "nrf24", "cc1101", "ir", "rfid", "gps", "sd", "led", "touch", "serial", "pcf", "display"}
DANGER = {0: 21, 1: 12, 2: 16}


def fail(msg):
    print("FAIL:", msg)
    return 1


def main() -> int:
    d = json.loads(REG.read_text())
    tools = d.get("tools", [])
    if len(tools) != 49:
        return fail(f"tool count {len(tools)} != 49")
    ids = [t["id"] for t in tools]
    if len(set(ids)) != 49:
        return fail("duplicate ids")
    cats = Counter(t["cat"] for t in tools)
    if dict(cats) != CATS:
        return fail(f"category counts {dict(cats)} != {CATS}")
    dangers = Counter(t["danger"] for t in tools)
    if dict(dangers) != DANGER:
        return fail(f"danger counts {dict(dangers)} != {DANGER}")
    for t in tools:
        tid, cat = t["id"], t["cat"]
        if not (tid.startswith(cat + ".") or (cat == "sys" and tid.startswith("tools."))):
            return fail(f"{tid}: id prefix does not match cat {cat}")
        if not t["caps"] or not set(t["caps"]) <= CAPS:
            return fail(f"{tid}: bad caps {t['caps']}")
        if not t["actions"] or not isinstance(t["actions"][0], dict):
            return fail(f"{tid}: actions must be non-empty objects")
        for a in t["actions"]:
            if a.get("danger", -1) != t["danger"]:
                return fail(f"{tid}: action danger mismatch")
            if t["danger"] > 0 and not (a.get("arm") and a.get("confirm")):
                return fail(f"{tid}: danger action must arm+confirm")
        if t["legacy"] is not True:
            return fail(f"{tid}: R3 legacy flag must be true")
    print(f"OK: 49 tools, cats={dict(cats)}, danger={dict(dangers)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
