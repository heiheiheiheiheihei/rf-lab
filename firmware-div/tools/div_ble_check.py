#!/usr/bin/env python3
"""Phone -> DIV BLE acceptance check (B3), driven over the WebView's devtools.

Why this exists: the DIV clients are the Android app and the watch, and the only
honest acceptance is "a real phone drives a real board". This script talks to the
WebView that the app already shows (div-console.html) through the Chrome DevTools
Protocol, so it exercises the real Java BLE stack and the real page, not a host
BLE emulation.

It needs: a phone with the debug APK installed and the console page open, plus
`adb` on PATH. It never installs, flashes or writes to the board's radio.

    python3 firmware-div/tools/div_ble_check.py                  # full flow
    python3 firmware-div/tools/div_ble_check.py --soak 180       # + 3 min soak
    python3 firmware-div/tools/div_ble_check.py --screens /tmp   # keep PNGs

Checks: scan finds RF-Lab-DIV, connect + hello (fw/49 tools), PIN auth, tools
pagination to 49 without corrupted lines, 1 Hz state, a danger-0 command with
ack, STOP (running and idle), and — with --soak — link stability.
"""
from __future__ import annotations

import argparse
import base64
import json
import os
import socket
import struct
import subprocess
import sys
import time
import urllib.request

ADDR = "80:45:6B:43:C1:E5"  # DIV V2 BLE address (base MAC + 1)
PKG = "dev.rflab.terminal"


# ---------------------------------------------------------------- websocket


def http_json(url: str):
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(urllib.request.Request(url, headers={"Host": "127.0.0.1"}), timeout=10) as r:
        return json.loads(r.read().decode())


class WS:
    def __init__(self, url: str, default_port: int = 9222, timeout: float = 20):
        assert url.startswith("ws://"), url
        hostport, path = url[5:].split("/", 1)
        host, port = (hostport.split(":") + [str(default_port)])[:2]
        self.sock = socket.create_connection((host, int(port)), timeout=timeout)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall((
            f"GET /{path} HTTP/1.1\r\nHost: {hostport}\r\nUpgrade: websocket\r\n"
            f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\n"
            f"Sec-WebSocket-Version: 13\r\n\r\n").encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise RuntimeError("devtools handshake closed")
            buf += chunk
        head = buf.split(b"\r\n\r\n", 1)[0]
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise RuntimeError("devtools handshake failed: " + head.decode("latin1"))
        self.buf = buf.split(b"\r\n\r\n", 1)[1]

    def _recv(self, n: int) -> bytes:
        while len(self.buf) < n:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise RuntimeError("devtools socket closed")
            self.buf += chunk
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def send(self, text: str):
        payload = text.encode()
        mask = os.urandom(4)
        header = bytearray([0x81])
        n = len(payload)
        if n < 126:
            header.append(0x80 | n)
        elif n < 65536:
            header.append(0x80 | 126)
            header += struct.pack(">H", n)
        else:
            header.append(0x80 | 127)
            header += struct.pack(">Q", n)
        self.sock.sendall(bytes(header) + mask +
                          bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))

    def recv(self) -> str:
        while True:
            b1, b2 = self._recv(2)
            n = b2 & 0x7F
            if n == 126:
                n = struct.unpack(">H", self._recv(2))[0]
            elif n == 127:
                n = struct.unpack(">Q", self._recv(8))[0]
            data = self._recv(n)
            opcode = b1 & 0x0F
            if opcode == 0x8:
                raise RuntimeError("devtools closed")
            if opcode in (0x1, 0x2):
                return data.decode("utf-8", "replace")


class CDP:
    def __init__(self, port: int = 9222):
        pages = http_json(f"http://127.0.0.1:{port}/json")
        target = next((p for p in pages if "div-console" in (p.get("url") or "")), None)
        if target is None:
            raise SystemExit("div-console.html is not open in the phone's WebView "
                             "(start the app and pick 'DIV 掌机')")
        self.ws = WS(target["webSocketDebuggerUrl"], default_port=port)
        self.seq = 0

    def call(self, method: str, params=None, timeout: float = 25):
        self.seq += 1
        mid = self.seq
        self.ws.send(json.dumps({"id": mid, "method": method, "params": params or {}}))
        deadline = time.time() + timeout
        while time.time() < deadline:
            msg = json.loads(self.ws.recv())
            if msg.get("id") == mid:
                return msg
        raise TimeoutError(method)

    def eval(self, expr: str, timeout: float = 25):
        res = self.call("Runtime.evaluate",
                        {"expression": expr, "returnByValue": True, "awaitPromise": True},
                        timeout).get("result", {})
        if "exceptionDetails" in res:
            raise RuntimeError("JS: " + json.dumps(res["exceptionDetails"])[:300])
        return res.get("result", {}).get("value")


# ---------------------------------------------------------------- helpers


class Checker:
    def __init__(self, cdp_port: int, screens: str | None):
        self.port = cdp_port
        self.screens = screens
        self.results: list[tuple[str, bool, str]] = []
        self.c = None

    # -- plumbing
    def adb(self, *args, check=False):
        return subprocess.run(["adb", *args], capture_output=True, text=True, check=check)

    def forward(self):
        pid = self.adb("shell", "pidof", PKG).stdout.strip()
        if not pid:
            raise SystemExit(f"{PKG} is not running; start it and pick 'DIV 掌机'")
        self.adb("forward", "--remove", f"tcp:{self.port}")
        out = self.adb("forward", f"tcp:{self.port}",
                       f"localabstract:webview_devtools_remote_{pid}")
        if out.returncode != 0:
            raise SystemExit("adb forward failed: " + out.stderr.strip())
        time.sleep(0.4)
        self.c = CDP(self.port)
        return self.c

    def check(self, name: str, ok: bool, detail="") -> bool:
        self.results.append((name, bool(ok), str(detail)))
        print(("PASS " if ok else "FAIL ") + name + (f" | {detail}" if detail else ""))
        return bool(ok)

    def shot(self, tag: str):
        if not self.screens:
            return
        os.makedirs(self.screens, exist_ok=True)
        with open(os.path.join(self.screens, tag + ".png"), "wb") as f:
            subprocess.run(["adb", "exec-out", "screencap", "-p"], stdout=f, check=True)

    def bridge(self, obj):
        self.c.eval("window.RFBridge.postMessage(" + json.dumps(json.dumps(obj)) + "); 'ok'")

    def log(self) -> str:
        return self.c.eval("document.getElementById('log').textContent") or ""

    def wait(self, expr: str, timeout: float, what: str = "") -> bool:
        t0 = time.time()
        while time.time() - t0 < timeout:
            try:
                if self.c.eval(expr):
                    return True
            except Exception:
                pass
            time.sleep(0.25)
        if what:
            print(f"   timeout waiting for {what}")
        return False

    # -- flow
    def run(self, soak: int = 0):
        c = self.forward()
        try:
            self.bridge({"op": "disconnect"})
        except Exception:
            pass
        time.sleep(1.2)
        c.call("Page.reload")
        time.sleep(2.5)
        c = self.forward()

        self.check("console page loaded", self.wait("!!document.getElementById('btnScan')", 15))
        self.shot("01-console")

        self.bridge({"op": "scan"})
        ok = self.wait("document.getElementById('devices').textContent.includes('RF-Lab-DIV')", 12)
        if not ok:
            self.bridge({"op": "scan"})
            ok = self.wait("document.getElementById('devices').textContent.includes('RF-Lab-DIV')", 15)
        self.check("scan finds RF-Lab-DIV", ok,
                   (c.eval("document.getElementById('devices').textContent") or "").strip()[:70])
        self.shot("02-scan")

        self.bridge({"op": "connect", "address": ADDR})
        ok = self.wait("document.getElementById('log').textContent.includes('HELLO')", 25)
        hello = [l for l in self.log().split("\n") if "HELLO" in l]
        self.check("connect + hello", ok, hello[-1][:80] if hello else "")
        fw = c.eval("document.getElementById('fw').textContent") or ""
        self.check("hello reports 49 tools", "49" in fw, fw)
        self.shot("03-connected")

        self.bridge({"op": "send", "line": json.dumps({"t": "auth", "pin": "1234", "cseq": 1})})
        ok = self.wait("document.getElementById('link').innerText === 'ONLINE'", 15)
        self.check("pin auth -> ONLINE", ok, c.eval("document.getElementById('link').innerText"))

        t0 = time.time()
        ok = self.wait("document.getElementById('toolList').children.length >= 49", 60, "49 tools")
        listed = c.eval("document.getElementById('toolList').children.length")
        self.check("tools pagination to 49", ok, f"listed={listed} in {time.time()-t0:.1f}s")
        corrupt = self.log().count("<< ")
        self.check("no corrupted lines", corrupt == 0, f"corrupt={corrupt}")
        self.shot("04-tools")

        s1 = c.eval("document.getElementById('stateLine').textContent")
        time.sleep(2.6)
        s2 = c.eval("document.getElementById('stateLine').textContent")
        self.check("state 1 Hz", bool(s1) and s1 != "--" and bool(s2), f"{s1} -> {s2}")

        # danger-0 command + STOP while running
        c.eval("""(()=>{const r=[...document.querySelectorAll('#toolList .tool')]
            .find(d=>d.textContent.includes('wifi.scan')); if(r) r.click(); return !!r;})()""")
        time.sleep(0.6)
        before = self.log().count("ACK")
        clicked = c.eval("""(()=>{const b=[...document.querySelectorAll('#actions button')]
            .find(x=>x.textContent==='SCAN'); if(b){b.click(); return true;} return false;})()""")
        ok = clicked and self.wait(
            f"document.getElementById('log').textContent.split('ACK').length-1 > {before}", 20)
        acks = [l for l in self.log().split("\n") if "ACK" in l]
        self.check("wifi.scan acknowledged", ok, acks[-1][:90] if acks else "")
        self.shot("05-scan-running")

        c.eval("document.getElementById('btnStop').click(); 'ok'")
        ok = self.wait("document.getElementById('log').textContent.includes('DONE wifi.scan')", 25)
        done = [l for l in self.log().split("\n") if "DONE wifi.scan" in l]
        self.check("stop -> DONE (idempotent)", ok, done[-1][:110] if done else "")

        before = self.log().count("ACK")
        c.eval("document.getElementById('btnStop').click(); 'ok'")
        ok = self.wait(
            f"document.getElementById('log').textContent.split('ACK').length-1 > {before}", 15)
        self.check("stop when idle acked", ok)
        self.shot("06-after-stop")

        # rows (contract §3.7.1): a full scan must produce a table on the phone
        c.eval("""(()=>{const r=[...document.querySelectorAll('#toolList .tool')]
            .find(d=>d.textContent.includes('wifi.scan')); if(r) r.click(); return !!r;})()""")
        time.sleep(0.6)
        c.eval("""(()=>{const b=[...document.querySelectorAll('#actions button')]
            .find(x=>x.textContent==='SCAN'); if(b){b.click(); return true;} return false;})()""")
        ok = self.wait("document.getElementById('log').textContent.includes('DONE wifi.scan')", 45,
                       "scan done for rows")
        time.sleep(2.0)
        rows = c.eval("document.querySelectorAll('#rtable tr').length") or 0
        cap = c.eval("document.getElementById('tcap').textContent") or ""
        cols = c.eval("JSON.stringify([...document.querySelectorAll('#rtable th')].map(t=>t.textContent))") or ""
        self.check("rows table has data", rows >= 2 and "行" in cap, f"tr={rows} cap={cap}")
        self.check("rows columns match descriptor", '"ssid"' in cols and '"rssi"' in cols, cols)
        self.shot("07-rows")

        if soak:
            errs0 = self.log().count("ERR ")
            corrupt0 = self.log().count("<< ")
            t0 = time.time()
            scans = 0
            while time.time() - t0 < soak:
                el = time.time() - t0
                if scans < 2 and el > 30 + scans * (soak / 3.0):
                    c.eval("""(()=>{const r=[...document.querySelectorAll('#toolList .tool')]
                        .find(d=>d.textContent.includes('wifi.scan')); if(r) r.click(); return !!r;})()""")
                    time.sleep(0.5)
                    c.eval("""(()=>{const b=[...document.querySelectorAll('#actions button')]
                        .find(x=>x.textContent==='SCAN'); if(b){b.click(); return true;} return false;})()""")
                    scans += 1
                time.sleep(10)
                link = c.eval("document.getElementById('link').innerText")
                state = c.eval("document.getElementById('stateLine').textContent")
                print(f"   [{el:5.0f}s] link={link} state={state}")
                if link != "ONLINE":
                    break
            txt = self.log()
            self.check("soak: link ONLINE", c.eval("document.getElementById('link').innerText") == "ONLINE",
                       f"{soak}s")
            self.check("soak: no transport errors", txt.count("ERR ") == errs0,
                       f"delta={txt.count('ERR ')-errs0}")
            self.check("soak: no corrupted lines", txt.count("<< ") == corrupt0,
                       f"corrupt={txt.count('<< ')}")
            self.shot("07-soak-end")

        fails = [r for r in self.results if not r[1]]
        print("\nSUMMARY: %d checks, %d failed" % (len(self.results), len(fails)))
        for name, ok, detail in self.results:
            print(("  PASS " if ok else "  FAIL ") + name + (f"  [{detail[:110]}]" if detail else ""))
        return 1 if fails else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--soak", type=int, default=0, help="extra soak seconds (0 = off)")
    ap.add_argument("--screens", default="", help="directory to store PNG screenshots")
    ap.add_argument("--cdp-port", type=int, default=9222)
    args = ap.parse_args()
    checker = Checker(args.cdp_port, args.screens or None)
    try:
        return checker.run(soak=args.soak)
    except RuntimeError as exc:
        print("ERROR:", exc)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
