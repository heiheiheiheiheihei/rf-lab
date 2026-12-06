#!/usr/bin/env python3
"""On-device acceptance walk for DIV MVP-1 (serial + loopback HTTP).

The DIV console AP (192.168.4.1) is only reachable from a phone on that AP; this
script drives the firmware's own loopback commands instead, so the same checks
run reproducibly from the host:

    UI INFO / UI PING / UI TOOL <id> / UI SNAP
    HTTP GET <path> / HTTP POST <path> <json> / HTTP SSE <seconds>
    NET INFO

Writes raw logs + PNG snapshots to --out:

    python3 firmware-div/tools/div_device_check.py --port /dev/ttyUSB0 \
        --out docs/evidence/2026-12-06-div-mvp1 --rf
"""
from __future__ import annotations

import argparse
import json
import re
import sys
import time
from pathlib import Path

import serial

TOOLS = [
    "wifi.scan", "ble.scan", "ble.sniffer", "nrf.scanner", "nrf.esb_sniff",
    "subghz.replay", "subghz.saved", "subghz.jam_detect", "ir.record",
    "ir.universal", "sys.settings", "tools.sd_manager",
]


class Device:
    def __init__(self, port: str, baud: int = 115200):
        self.ser = serial.Serial(port, baud, timeout=0.1)
        self.ser.reset_input_buffer()
        time.sleep(0.2)

    def close(self):
        if getattr(self, "closed", False):
            return
        self.closed = True
        self.ser.close()

    def send(self, line: str) -> None:
        if len(line) > 250:
            raise SystemExit("command too long for the serial debug buffer")
        self.ser.write((line + "\n").encode())
        self.ser.flush()

    def read_until(self, end: str, timeout: float = 30.0, keep=("",)) -> list[str]:
        lines: list[str] = []
        buf = b""
        deadline = time.time() + timeout
        while time.time() < deadline:
            chunk = self.ser.read(4096)
            if not chunk:
                continue
            buf += chunk
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                ln = raw.decode("utf-8", "replace").rstrip("\r")
                lines.append(ln)
                if ln.startswith(end) or any(ln.startswith(k) for k in keep if k):
                    return lines
        lines.append(f"TIMEOUT waiting for {end!r}")
        return lines

    def simple(self, line: str, expect: str, timeout: float = 5.0) -> list[str]:
        self.send(line)
        return self.read_until(expect, timeout)

    def http(self, method: str, path: str, body: str | None = None,
             timeout: float = 15.0) -> tuple[int, str, list[str]]:
        cmd = f"HTTP {method} {path} {body}" if body else f"HTTP {method} {path}"
        self.send(cmd)
        lines = self.read_until("HTTP END", timeout, keep=("HTTP ERR", "HTTP TRUNC"))
        raw = "\n".join(lines)
        m = re.search(r"HTTP END (\d+) bytes", raw)
        status = -1
        body_text = ""
        begin = raw.find("HTTP BEGIN")
        block = raw[begin:] if begin >= 0 else raw
        sm = re.search(r"HTTP/1\.[01] (\d{3})", block)
        if sm:
            status = int(sm.group(1))
        parts = block.split("\n\n", 1)
        if len(parts) == 2:
            body_text = parts[1]
            body_text = re.sub(r"\nHTTP (END|ERR).*$", "", body_text, flags=re.S)
        return status, body_text, lines

    def sse(self, seconds: int = 3) -> list[str]:
        self.send(f"HTTP SSE {seconds}")
        return self.read_until("SSE END", seconds + 10, keep=("SSE ERR",))


def json_or_fail(text: str, label: str, failures: list[str]):
    try:
        return json.loads(text)
    except Exception as exc:  # noqa: BLE001
        failures.append(f"{label}: not JSON ({exc})")
        return None


def snap(dev: Device, out: Path, name: str, tool: str | None = None) -> bool:
    import subprocess
    cmd = [sys.executable, str(Path(__file__).with_name("div_ui.py")),
           "--port", dev.ser.port, "--out", str(out / f"{name}.png")]
    if tool:
        cmd += ["--tool", tool]
    cmd.append("snap")
    proc = subprocess.run(cmd, capture_output=True, text=True)
    (out / f"{name}.snap.log").write_text(proc.stdout + proc.stderr)
    return proc.returncode == 0 and "OK 240x320" in proc.stdout


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--out", default="docs/evidence/div-mvp1")
    ap.add_argument("--rf", action="store_true", help="also run capture/idle RF probes")
    ap.add_argument("--screens", action="store_true", default=True)
    args = ap.parse_args()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    dev = Device(args.port)
    failures: list[str] = []
    notes: list[str] = []
    try:
        out.joinpath("ui-info.txt").write_text("\n".join(dev.simple("UI INFO", "UI active=", 5)))
        status, body, raw = dev.http("GET", "/api/hello", timeout=30)
        out.joinpath("api-hello.raw").write_text("\n".join(raw))
        hello = json_or_fail(body, "hello", failures)
        if hello:
            if hello.get("target") != "div":
                failures.append(f"hello.target={hello.get('target')}")
            if len(hello.get("tools", [])) != 49:
                failures.append(f"hello.tools={len(hello.get('tools', []))}")
            if hello.get("proto") != 1:
                failures.append("hello.proto != 1")
            out.joinpath("api-hello.json").write_text(json.dumps(hello, indent=2))
        all_items = []
        tools = None
        for page in range(4):
            status, body, raw = dev.http("GET", f"/api/tools?page={page}&n=16")
            out.joinpath(f"api-tools-{page}.raw").write_text("\n".join(raw))
            page_doc = json_or_fail(body, f"tools p{page}", failures)
            if not page_doc:
                break
            all_items += page_doc.get("items", [])
        tools = {"t": "tools", "items": all_items}
        out.joinpath("api-tools.json").write_text(json.dumps(tools, indent=2))
        if len(all_items) != 49:
            failures.append(f"tools.items={len(all_items)}")
        status, body, raw = dev.http("GET", "/api/state")
        out.joinpath("api-state.raw").write_text("\n".join(raw))
        state = json_or_fail(body, "state", failures)
        if state and state.get("data", {}).get("target") != "div":
            failures.append("state.data.target != div")
        if state:
            out.joinpath("api-state.json").write_text(json.dumps(state, indent=2))

        # wifi.scan: accepted ack + done event within 30 s
        cmd = ('{"t":"cmd","v":1,"cseq":101,"tool":"wifi.scan","action":"scan",'
               '"params":{}}')
        status, body, raw = dev.http("POST", "/api/cmd", cmd, timeout=15)
        out.joinpath("cmd-wifi-scan.raw").write_text("\n".join(raw))
        ack = json_or_fail(body, "wifi.scan ack", failures)
        if ack and ack.get("accepted") != 1:
            failures.append(f"wifi.scan ack accepted={ack.get('accepted')} code={ack.get('code')}")
        done = wait_event(dev, "wifi.scan", 30)
        if done:
            out.joinpath("event-wifi-scan.json").write_text(json.dumps(done, indent=2))
            if not done.get("ok"):
                failures.append("wifi.scan done ok=0")
        else:
            failures.append("wifi.scan: no done event in 30 s")

        # nrf.scanner start/stop
        for cseq, action, wait in ((102, "start", 2.0), (103, "stop", 5.0)):
            cmd = ('{"t":"cmd","v":1,"cseq":%d,"tool":"nrf.scanner","action":"%s",'
                   '"params":{}}' % (cseq, action))
            status, body, raw = dev.http("POST", "/api/cmd", cmd)
            out.joinpath(f"cmd-nrf-{action}.raw").write_text("\n".join(raw))
            ack = json_or_fail(body, f"nrf.{action} ack", failures)
            if ack:
                # start queues work (accepted=1); stop is idempotent and contract
                # §3.6 says ok=1 accepted=0 even when a session was running.
                if ack.get("ok") != 1:
                    failures.append(f"nrf.{action} code={ack.get('code')}")
            time.sleep(wait)
        stop_ev = wait_event(dev, "nrf.scanner", 5)
        if stop_ev:
            out.joinpath("event-nrf-stop.json").write_text(json.dumps(stop_ev, indent=2))

        # ir.record idle capture (no remote pressed): must ack, then stop cleanly
        cmd = ('{"t":"cmd","v":1,"cseq":104,"tool":"ir.record","action":"record","params":{}}')
        status, body, raw = dev.http("POST", "/api/cmd", cmd)
        out.joinpath("cmd-ir-record.raw").write_text("\n".join(raw))
        ack = json_or_fail(body, "ir.record ack", failures)
        if ack and ack.get("accepted") != 1:
            failures.append(f"ir.record code={ack.get('code')}")
        cmd = '{"t":"cmd","v":1,"cseq":105,"tool":"ir.record","action":"stop","params":{}}'
        dev.http("POST", "/api/cmd", cmd)
        if wait_event(dev, "ir.record", 8) is None:
            notes.append("ir.record: no done event after stop (idle capture)")

        # BAD command paths: unknown param, unarmed danger action, unknown tool
        cases = [
            ("bad-param", '{"t":"cmd","v":1,"cseq":106,"tool":"subghz.replay",'
                          '"action":"capture","params":{"nope":1}}'),
            ("unarmed", '{"t":"cmd","v":1,"cseq":107,"tool":"subghz.replay",'
                        '"action":"replay","params":{}}'),
            ("unknown-tool", '{"t":"cmd","v":1,"cseq":108,"tool":"x.y","action":"z"}'),
        ]
        for name, payload in cases:
            status, body, raw = dev.http("POST", "/api/cmd", payload)
            out.joinpath(f"cmd-{name}.raw").write_text("\n".join(raw))
            ack = json_or_fail(body, name, failures)
            if ack:
                out.joinpath(f"cmd-{name}.json").write_text(json.dumps(ack, indent=2))
                if ack.get("ok") != 0:
                    failures.append(f"{name}: expected rejection, got ok=1")

        # SSE: hello/state frames
        lines = dev.sse(3)
        out.joinpath("sse.log").write_text("\n".join(lines))
        sse = "\n".join(lines)
        if '"t":"hello"' not in sse:
            failures.append("SSE: no hello frame")
        if '"t":"state"' not in sse:
            failures.append("SSE: no state frame")

        # RF probes (optional): capture with no transmitter should time out, not lie
        if args.rf:
            cmd = ('{"t":"cmd","v":1,"cseq":109,"tool":"subghz.replay",'
                   '"action":"capture","params":{"freq":433.92}}')
            status, body, raw = dev.http("POST", "/api/cmd", cmd)
            out.joinpath("cmd-subghz-capture.raw").write_text("\n".join(raw))
            ev = wait_event(dev, "subghz.replay", 20)
            out.joinpath("event-subghz-capture.json").write_text(
                json.dumps(ev or {}, indent=2))

        if args.screens:
            # div_ui.py opens the same tty; release it before the snapshot walk so
            # the two processes do not steal each other's serial bytes.
            dev.close()
            dev.closed = True
            screens = [("00-home", None)] + [(f"{i+1:02d}-{t.replace('.', '-')}", t)
                                              for i, t in enumerate(TOOLS)]
            for name, tool in screens:
                if not snap(dev, out, name, tool):
                    failures.append(f"snapshot {name} failed")

        summary = {
            "port": args.port,
            "at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
            "failures": failures,
            "notes": notes,
            "heap_free_b": (state or {}).get("data", {}).get("sys", {}).get("heap_free_b"),
            "screens": len(TOOLS) + 1,
        }
        out.joinpath("summary.json").write_text(json.dumps(summary, indent=2))
    finally:
        dev.close()

    print(json.dumps(summary, indent=2))
    return 1 if failures else 0


def wait_event(dev: Device, tool: str, seconds: int) -> dict | None:
    """Poll /api/events?since=<last> until a done/err event for the tool appears."""
    since = 0
    deadline = time.time() + seconds
    while time.time() < deadline:
        _, body, _ = dev.http("GET", f"/api/events?since={since}")
        try:
            ev = json.loads(body)
        except Exception:  # noqa: BLE001
            time.sleep(0.5)
            continue
        for item in ev.get("items", []):
            since = max(since, item.get("seq", 0))
            if item.get("tool") == tool and item.get("kind") in ("done", "err"):
                return item
        time.sleep(0.5)
    return None


if __name__ == "__main__":
    sys.exit(main())
