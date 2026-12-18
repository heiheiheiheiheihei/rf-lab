#!/usr/bin/env python3
"""Validate the JSON that div_core_test emitted (structure of the real envelopes)."""
import json
import sys
from pathlib import Path


def load(d, name):
    return json.loads((d / name).read_text())


def main(d):
    d = Path(d)
    hello = load(d, "hello.json")
    assert hello["t"] == "hello" and hello["v"] == 1
    assert hello["target"] == "div" and hello["board"] == "esp32-div-v2"
    assert hello["proto"] == 1
    assert len(hello["tools"]) == 49, len(hello["tools"])
    assert hello["tools_meta"]["n"] == 49
    assert len(hello["caps"]["list"]) >= 12
    assert "cc1101" in hello["caps"]["list"] and "sd" in hello["caps"]["list"]
    assert all(t["gate"] in ("ok", "cap_missing", "busy") for t in hello["tools"])
    rfid = [t for t in hello["tools"] if t["id"] == "rfid.reader"][0]
    assert rfid["gate"] == "ok", "all caps means no gate"  # gate uses provided mask
    assert hello["limits"]["state_hz"] == 5
    assert "http" not in hello["caps"]["transport"] and "sse" not in hello["caps"]["transport"]
    assert hello["caps"]["transport"]["ble"]["name"] == "RF-Lab-DIV"

    tools = load(d, "tools.json")
    items = tools["items"]
    assert len(items) == 49
    assert len({t["id"] for t in items}) == 49
    for t in items:
        assert t["caps"] and t["actions"]
        assert all(a["danger"] <= 2 for a in t["actions"])
        for a in t["actions"]:
            if a["danger"]:
                assert a["arm"] == 1 and a["confirm"] == 1
        assert "gate" in t
    sub = [t for t in items if t["id"] == "subghz.replay"][0]
    assert sub["legacy"] == 0
    assert [a["k"] for a in sub["actions"]] == ["capture", "replay", "stop"]
    assert sub["params"][0]["k"] == "freq" and sub["params"][0]["v"] == [315, 390, 433.075, 433.42, 433.92, 434.42, 434.65, 434.7, 434.75, 434.775, 868.35, 915]
    assert sub["params"][0]["d"] == 433.92
    assert sub["stream"]["k"] == "log"

    state = load(d, "state.json")
    assert state["t"] == "state"
    assert state["data"]["target"] == "div"
    assert state["data"]["net"]["mode"] == "off"
    assert state["data"]["net"]["ap_on"] == 0
    assert state["data"]["rf"]["busy"] == 0

    caps = load(d, "caps.json")
    assert caps["ver"] == 1 and caps["target"] == "div"
    assert caps["sd"]["mount_hz"] == 1000000
    assert caps["battery"]["state"] == "unsupported"
    assert [n["tx"] for n in caps["nrf24"]] == ["ok", "weak", "ok"]

    ev = load(d, "events.json")
    assert ev["t"] == "events"
    assert ev["since_too_old"] == 1
    assert len(ev["items"]) == 32
    assert ev["items"][0]["seq"] < ev["items"][-1]["seq"]

    recent = load(d, "events-recent.json")
    assert "since_too_old" not in recent
    assert len(recent["items"]) == 5, len(recent["items"])

    ack = load(d, "ack.json")
    assert ack["t"] == "ack" and ack["cseq"] == 7 and ack["accepted"] == 1
    assert ack["code"] == 0 and ack["ok"] == 1

    print("OK: envelopes sane (hello/tools/state/caps/events/ack)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
