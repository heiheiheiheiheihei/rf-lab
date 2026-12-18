#!/usr/bin/env python3
"""Host-side validation of the DIV tool registry (no device).

Covers docs/06-div-ui-contract.md §4.8 V1–V12 and the §5.1/§5.3 counts.
The schema is enforced here (not at runtime): a bad descriptor must fail the
build, not silently hide a tool.
"""
import json
import re
import sys
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
REG = HERE / "tools.json"
CATS = {"wifi": 11, "ble": 9, "nrf": 6, "subghz": 5, "ir": 3, "rfid": 8, "gps": 2, "sys": 5}
CAPS = {"display", "touch", "pcf", "i2c", "sd", "ir", "led", "cc1101", "nrf24",
        "wifi", "ble", "serial", "gps", "rfid", "battery"}
DANGER = {0: 21, 1: 12, 2: 16}
ID_RE = re.compile(r"^[a-z][a-z0-9]{0,15}(\.[a-z][a-z0-9_]{0,31})+$")
KEY_RE = re.compile(r"^[a-z][a-z0-9_]*$")
ACTION_RE = re.compile(r"^[a-z][a-z0-9_]{0,15}$")
SERVICE_TOOLS = {
    "wifi.scan", "ble.scan", "ble.sniffer", "nrf.scanner", "nrf.esb_sniff",
    "subghz.replay", "subghz.saved", "subghz.jam_detect", "subghz.jammer",
    "wifi.packet_monitor", "wifi.beacon_spam", "wifi.deauth", "wifi.probe_flood",
    "wifi.deauth_detect", "wifi.captive_portal", "wifi.hidden_ssid",
    "wifi.wps_scan", "wifi.arp_scan", "wifi.karma", "subghz.brute",
    "ble.airtag_sniff", "ble.skimmer", "ble.spoofer",
    "ble.sour_apple", "ble.airtag_spoof", "ble.jammer", "nrf.proto_kill",
    "nrf.mousejack_scan", "nrf.mousejack_inject", "nrf.esb_replay",
    "ir.record", "ir.universal", "ir.saved", "sys.settings", "tools.sd_manager",
}


def fail(msg):
    print("FAIL:", msg)
    return 1


def check_param(tid, p):
    for field in ("k", "t"):
        if field not in p:
            return f"{tid}: param missing {field}"
    if not KEY_RE.match(p["k"]):
        return f"{tid}: param key {p['k']}"
    t = p["t"]
    if t == "enum":
        if not isinstance(p.get("v"), list) or not 1 <= len(p["v"]) <= 12:
            return f"{tid}.{p['k']}: enum v"
        if "d" in p and p["d"] not in p["v"]:
            return f"{tid}.{p['k']}: default not in v"
    elif t == "range":
        for field in ("min", "max"):
            if not isinstance(p.get(field), (int, float)):
                return f"{tid}.{p['k']}: range {field}"
        if not p["min"] < p["max"]:
            return f"{tid}.{p['k']}: range min<max"
        if not isinstance(p.get("step"), (int, float)) or p["step"] <= 0:
            return f"{tid}.{p['k']}: range step"
        if "d" in p and not p["min"] <= p["d"] <= p["max"]:
            return f"{tid}.{p['k']}: range default"
    elif t == "bool":
        if "d" in p and p["d"] not in (0, 1):
            return f"{tid}.{p['k']}: bool default"
    elif t == "text":
        ml = p.get("maxlen")
        if not isinstance(ml, int) or not 1 <= ml <= 64:
            return f"{tid}.{p['k']}: text maxlen"
    elif t == "ref":
        if p.get("kind") not in ("subghz", "ir", "file"):
            return f"{tid}.{p['k']}: ref kind"
    else:
        return f"{tid}.{p['k']}: unknown type {t}"
    if p.get("req") not in (None, 0, 1):
        return f"{tid}.{p['k']}: req"
    return None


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

    total = 0
    for t in tools:
        tid, cat = t["id"], t["cat"]
        if not ID_RE.match(tid) or len(tid) > 48:
            return fail(f"{tid}: id regex/length")
        if cat not in CATS:
            return fail(f"{tid}: cat {cat}")
        if not (tid.startswith(cat + ".") or (cat == "sys" and tid.startswith("tools."))):
            return fail(f"{tid}: id prefix does not match cat {cat}")
        if not t["caps"] or len(t["caps"]) > 4 or len(set(t["caps"])) != len(t["caps"]):
            return fail(f"{tid}: caps 1–4 unique")
        if not set(t["caps"]) <= CAPS:
            return fail(f"{tid}: bad caps {t['caps']}")
        if not isinstance(t["name"], str) or not 1 <= len(t["name"]) <= 24:
            return fail(f"{tid}: name length")
        if t["legacy"] != (tid not in SERVICE_TOOLS):
            return fail(f"{tid}: legacy flag should be {tid not in SERVICE_TOOLS}")
        if t.get("phone_only") and sum(1 for a in t["actions"] if a.get("danger") == 1) > 1:
            return fail(f"{tid}: V10 phone_only")
        params = t.get("params", [])
        if len(params) > 8:
            return fail(f"{tid}: >8 params")
        if len({p["k"] for p in params}) != len(params):
            return fail(f"{tid}: duplicate param keys")
        for p in params:
            err = check_param(tid, p)
            if err:
                return fail(err)
        actions = t["actions"]
        if not 1 <= len(actions) <= 6:
            return fail(f"{tid}: actions 1–6")
        if len({a["k"] for a in actions}) != len(actions):
            return fail(f"{tid}: duplicate action keys")
        for a in actions:
            if not ACTION_RE.match(a["k"]):
                return fail(f"{tid}.{a['k']}: action key")
            if a.get("danger") not in (0, 1, 2):
                return fail(f"{tid}.{a['k']}: danger")
            if a["danger"] > t["danger"]:
                return fail(f"{tid}.{a['k']}: action danger > tool danger")
            if a["danger"] and not (a.get("arm") and a.get("confirm")):
                return fail(f"{tid}.{a['k']}: danger must arm+confirm")
            if not a["danger"] and (a.get("arm") or a.get("confirm")):
                return fail(f"{tid}.{a['k']}: non-danger must not arm/confirm")
            if a.get("stop") and a["danger"]:
                return fail(f"{tid}.{a['k']}: stop must be danger 0")
            if a.get("result") not in (None, "event", "none"):
                return fail(f"{tid}.{a['k']}: result")
        status = t.get("status", [])
        if len(status) > 8 or len({s["k"] for s in status}) != len(status):
            return fail(f"{tid}: status")
        for s in status:
            if not KEY_RE.match(s["k"]) or s["t"] not in ("enum", "bool", "i16", "u16", "u32", "i32", "text"):
                return fail(f"{tid}.{s['k']}: status field")
            if s["t"] == "enum" and not (1 <= len(s.get("v", [])) <= 8):
                return fail(f"{tid}.{s['k']}: status enum v")
        st = t.get("stream")
        if st:
            if st["k"] not in ("log", "table", "spectrum", "map"):
                return fail(f"{tid}: stream k")
            if not 1 <= st.get("max", 0) <= 512:
                return fail(f"{tid}: stream max")
            if st["k"] == "table":
                fs = st.get("fields", [])
                if not 1 <= len(fs) <= 8:
                    return fail(f"{tid}: table fields")
                for f in fs:
                    if not KEY_RE.match(f["k"]) or f["t"] not in ("i16", "u16", "u32", "i32", "text"):
                        return fail(f"{tid}: table field")
        size = len(json.dumps(t, separators=(",", ":"), sort_keys=True))
        if size > 900:
            return fail(f"{tid}: descriptor {size} B > 900")
        total += size
    if total > 24000:
        return fail(f"descriptors total {total} B > 24000")
    print(f"OK: 49 tools, cats={dict(cats)}, danger={dict(dangers)}, "
          f"legacy={sum(1 for t in tools if t['legacy'])}, desc={total} B")
    return 0


if __name__ == "__main__":
    sys.exit(main())
