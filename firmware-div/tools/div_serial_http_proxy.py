#!/usr/bin/env python3
"""Host-side HTTP/SSE proxy to the DIV console over the serial debug tunnel.

Why this exists: the DIV V2 brings up its own AP `DIV-R1` (192.168.4.1) and the
DSH host has no WiFi NIC (only wired LAN), so the host browser cannot reach the
console directly. This proxy serves the *real* built page (the same gzip the
firmware embeds) and forwards `/api/*` to the firmware's own loopback HTTP
commands (firmware-div/src/div_debug.cpp: `HTTP GET/POST/SSE`, `SSE HEX`), so a
host browser exercises the shipped page against real device responses.

Honest boundary: this bypasses the WiFi/TCP path. It proves the page, the JSON
shapes and SSE parsing against the device; it does NOT prove phone-on-AP access.

    python3 firmware-div/tools/div_serial_http_proxy.py --port /dev/ttyUSB0 \
        --listen 127.0.0.1:8099
"""
from __future__ import annotations

import argparse
import gzip
import html
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse

import serial

ROOT = Path(__file__).resolve().parents[2]
PAGE_GZ = ROOT / "firmware-div/src/web/index.html.gz"


class DevError(RuntimeError):
    pass


class Dev:
    """Serial console wrapper for the HTTP debug commands."""

    def __init__(self, port: str, baud: int = 115200):
        self.ser = serial.Serial(port, baud, timeout=0.05)
        self.lock = threading.Lock()
        self.buf = b""
        time.sleep(0.3)
        self.ser.reset_input_buffer()

    # ── low level ────────────────────────────────────────────────────────────
    def _fill(self, deadline: float) -> None:
        if time.time() > deadline:
            raise DevError("timeout")
        chunk = self.ser.read(4096)
        if chunk:
            self.buf += chunk
        else:
            time.sleep(0.005)

    def _until(self, marker: bytes, deadline: float) -> bytes:
        while marker not in self.buf:
            self._fill(deadline)
        i = self.buf.index(marker) + len(marker)
        out, self.buf = self.buf[:i], self.buf[i:]
        return out

    def _exact(self, n: int, deadline: float) -> bytes:
        while len(self.buf) < n:
            self._fill(deadline)
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def _line(self, deadline: float) -> bytes:
        while b"\n" not in self.buf:
            self._fill(deadline)
        i = self.buf.index(b"\n") + 1
        out, self.buf = self.buf[:i], self.buf[i:]
        return out

    def _start(self, line: str, begin: bytes, timeout: float) -> None:
        self.buf = b""
        self.ser.reset_input_buffer()
        self.ser.write((line + "\n").encode())
        self.ser.flush()
        deadline = time.time() + timeout
        while begin not in self.buf:
            self._fill(deadline)
        i = self.buf.index(begin)
        self.buf = self.buf[i + len(begin):]

    # ── request/response ─────────────────────────────────────────────────────
    def request(self, method: str, path: str, body: str | None = None,
                timeout: float = 30.0) -> tuple[int, bytes]:
        line = f"HTTP {method} {path}" + (f" {body}" if body is not None else "")
        if len(line) > 240:
            raise DevError("command too long for the serial debug buffer")
        with self.lock:
            self._start(line, b"HTTP BEGIN", timeout)
            deadline = time.time() + timeout
            head = self._until(b"\r\n\r\n", deadline)
            # The probe prints shell/service log lines on the same UART; drop
            # anything before the status line so the status is not lost.
            k = head.find(b"HTTP/")
            if k > 0:
                head = head[k:]
            text = head.decode("utf-8", "replace")
            lines = text.split("\r\n")
            status = 500
            if lines and lines[0].startswith("HTTP/"):
                try:
                    status = int(lines[0].split()[1])
                except (IndexError, ValueError):
                    pass
            hdrs: dict[str, str] = {}
            for ln in lines[1:]:
                if ":" in ln:
                    k, v = ln.split(":", 1)
                    hdrs[k.strip().lower()] = v.strip()
            if hdrs.get("transfer-encoding", "").lower() == "chunked":
                # div_debug.cpp's HTTP probe already de-chunks before printing,
                # but leaves the original headers untouched. The body is therefore
                # plain and terminated by the "\nHTTP END" marker.
                block = self._until(b"\nHTTP END", deadline)
                data = block[: -len(b"\nHTTP END")]
            else:
                size = int(hdrs.get("content-length", "0") or "0")
                data = self._exact(size, deadline) if size else b""
            if hdrs.get("transfer-encoding", "").lower() != "chunked":
                self._until(b"HTTP END", deadline)
            return status, data

    def sse_hex(self, seconds: int = 2, since: int = 0, timeout: float = 12.0) -> bytes:
        cmd = f"SSE HEX {seconds}" + (f" {since}" if since else "")
        with self.lock:
            self._start(cmd, b"SSEHEX BEGIN", timeout)
            deadline = time.time() + timeout
            out = bytearray()
            while True:
                line = self._line(deadline)
                s = line.strip()
                if s == b"SSEHEX END":
                    return bytes(out)
                if s.startswith(b"SH "):
                    try:
                        out += bytes.fromhex(s[3:].decode())
                    except ValueError as exc:
                        raise DevError("bad SSE hex line") from exc


def dechunk(raw: bytes) -> bytes:
    """Decode one HTTP/1.1 chunked body from a full response (headers+body)."""
    i = raw.find(b"\r\n\r\n")
    if i < 0:
        return b""
    i += 4
    out = bytearray()
    while i < len(raw):
        j = raw.find(b"\r\n", i)
        if j < 0:
            break
        try:
            size = int(raw[i:j].strip() or b"0", 16)
        except ValueError:
            break
        i = j + 2
        if size == 0:
            break
        out += raw[i:i + size]
        i += size + 2
    return bytes(out)


def sse_frames(raw: bytes):
    """Split an SSE byte stream into frames (payload minus trailing blank line)."""
    body = dechunk(raw)
    for frame in body.split(b"\n\n"):
        if frame.strip():
            yield frame


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    dev: Dev
    page_gz: bytes

    def log_message(self, fmt, *args):  # keep the proxy console quiet
        pass

    def _cors(self) -> None:
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Cache-Control", "no-store")

    def _send(self, status: int, body: bytes, ctype: str = "application/json; charset=utf-8",
              extra: dict[str, str] | None = None) -> None:
        self.send_response(status)
        self._cors()
        if ctype:
            self.send_header("Content-Type", ctype)
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
        print(f"{self.command} {self.path} {status} {len(body)}", flush=True)

    def do_OPTIONS(self) -> None:
        self.send_response(204)
        self._cors()
        self.send_header("Access-Control-Allow-Methods", "GET,POST,OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type,Last-Event-ID")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_GET(self) -> None:
        u = urlparse(self.path)
        try:
            if u.path in ("/", "/index.html"):
                self._send(200, self.page_gz, "text/html; charset=utf-8",
                           {"Content-Encoding": "gzip"})
                return
            if u.path == "/favicon.ico":
                self._send(204, b"", "")
                return
            if u.path == "/api/sse":
                self.serve_sse()
                return
            if u.path == "/api/tools" and "page=" not in u.query:
                items = []
                for page in range(4):
                    st, body = self.dev.request("GET", f"/api/tools?page={page}&n=16")
                    doc = json.loads(body)
                    items += doc.get("items", [])
                self._send(200, json.dumps({"t": "tools", "v": 1, "seq": 0,
                                            "items": items}).encode())
                return
            if u.path.startswith("/api/"):
                # The full hello is 12.4 KB; the serial probe buffer is 16 KB and
                # loses the allocation under heap pressure, so the tunnel asks
                # for the additive lite form (caps/limits, no summaries). The
                # page then fetches /api/tools for the full descriptor set.
                path = ("/api/hello?lite=1" if u.path == "/api/hello"
                        else u.path + (("?" + u.query) if u.query else ""))
                st, body = self.dev.request("GET", path)
                self._send(st if st else 200, body)
                return
            self._send(404, b'{"error":"not found"}')
        except (DevError, TimeoutError) as exc:
            self._send(504, json.dumps({"error": "device timeout", "why": str(exc)}).encode())

    def do_POST(self) -> None:
        u = urlparse(self.path)
        if u.path != "/api/cmd":
            self._send(404, b'{"error":"not found"}')
            return
        try:
            n = int(self.headers.get("Content-Length", "0") or "0")
            body = self.rfile.read(n).decode("utf-8", "replace")
            st, data = self.dev.request("POST", "/api/cmd", body)
            self._send(st if st else 200, data)
        except (DevError, TimeoutError) as exc:
            self._send(504, json.dumps({"error": "device timeout", "why": str(exc)}).encode())

    def serve_sse(self) -> None:
        print("SSE open", flush=True)
        self.send_response(200)
        self._cors()
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("X-Accel-Buffering", "no")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        hello_seen = False
        since = 0

        def chunk(payload: bytes) -> None:
            self.wfile.write(b"%x\r\n" % len(payload) + payload + b"\r\n")
            self.wfile.flush()

        try:
            while True:
                try:
                    # Reconnect with ?since=<lastSeq> so events emitted while the
                    # serial tunnel was between cycles are replayed, not lost.
                    raw = self.dev.sse_hex(1, since)
                except (DevError, TimeoutError):
                    chunk(b": proxy-device-timeout\n\n")
                    time.sleep(0.5)
                    continue
                for frame in sse_frames(raw):
                    if b'"t":"hello"' in frame:
                        if hello_seen:
                            continue
                        hello_seen = True
                    chunk(frame + b"\n\n")
                    for part in frame.split(b"data:"):
                        try:
                            msg = json.loads(part.decode("utf-8", "replace").strip())
                        except Exception:
                            continue
                        if isinstance(msg, dict) and isinstance(msg.get("seq"), int):
                            since = max(since, msg["seq"])
                time.sleep(0.02)
        except (BrokenPipeError, ConnectionResetError):
            print("SSE closed by peer", flush=True)
            return
        finally:
            try:
                self.wfile.write(b"0\r\n\r\n")
                self.wfile.flush()
            except Exception:
                pass


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--listen", default="127.0.0.1:8099")
    args = ap.parse_args()

    if not PAGE_GZ.exists():
        print(f"missing {PAGE_GZ}; run tools/build_web.py --target div", file=sys.stderr)
        return 1

    Handler.dev = Dev(args.port, args.baud)
    Handler.page_gz = PAGE_GZ.read_bytes()
    host, port = args.listen.rsplit(":", 1)

    class Server(ThreadingHTTPServer):
        request_queue_size = 64  # browser + SSE + burst of API calls
        daemon_threads = True

    srv = Server((host, int(port)), Handler)
    print(f"proxy {args.listen} -> {args.port} (page {len(Handler.page_gz)} B gz)")
    srv.serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
