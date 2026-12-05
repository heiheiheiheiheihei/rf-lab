#!/usr/bin/env python3
"""Host-side DIV UI probe: inject keys/taps and capture the TFT over serial.

The firmware exposes test-only commands (firmware-div/src/div_debug.cpp):

    UI INFO / UI HOME / UI TOOL <id> / UI KEY <U|D|L|R|S> / UI TAP <x> <y>
    UI SNAP  -> "SNAP 240 320", RLE "<pixel:4hex><count:4hex>" lines, "SNAP END"

Examples:
    python3 firmware-div/tools/div_ui.py --port /dev/ttyUSB0 info
    python3 firmware-div/tools/div_ui.py --port /dev/ttyUSB0 key DOWN --key SELECT
    python3 firmware-div/tools/div_ui.py --port /dev/ttyUSB0 --out /tmp/home.png snap
    python3 firmware-div/tools/div_ui.py --port /dev/ttyUSB0 --out /tmp/tool.png \
        --tool subghz.replay snap
"""
from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

import serial
from PIL import Image


class Probe:
    def __init__(self, port: str, baud: int = 115200) -> None:
        self.ser = serial.Serial(port, baud, timeout=0.1)
        self.ser.reset_input_buffer()
        time.sleep(0.2)

    def close(self) -> None:
        self.ser.close()

    def send(self, line: str) -> None:
        self.ser.write((line + "\n").encode())
        self.ser.flush()

    def readline(self, timeout: float = 3.0) -> str:
        end = time.time() + timeout
        buf = b""
        while time.time() < end:
            chunk = self.ser.readline()
            if chunk:
                return chunk.decode("utf-8", "replace").strip()
        return ""

    def cmd(self, line: str, expect: str = "UI ", timeout: float = 3.0) -> str:
        self.send(line)
        end = time.time() + timeout
        while time.time() < end:
            ln = self.readline(timeout)
            if ln.startswith(expect):
                return ln
        raise SystemExit(f"no reply to {line!r}")

    def snap(self, timeout: float = 20.0) -> tuple[int, int, bytes]:
        self.send("UI SNAP")
        end = time.time() + timeout
        header = ""
        while time.time() < end:
            ln = self.readline(timeout)
            if ln.startswith("SNAP "):
                header = ln
                break
        if not header:
            raise SystemExit("no SNAP header (is the shell active?)")
        parts = header.split()
        if len(parts) != 3:
            raise SystemExit(f"bad SNAP header: {header!r}")
        w, h = int(parts[1]), int(parts[2])
        runs: list[tuple[int, int]] = []
        while time.time() < end:
            ln = self.readline(timeout)
            if ln == "SNAP END":
                break
            if not ln or ln.startswith("UI "):
                continue
            if len(ln) != 8:
                raise SystemExit(f"bad RLE line: {ln!r}")
            runs.append((int(ln[0:4], 16), int(ln[4:8], 16)))
        else:
            raise SystemExit("SNAP did not finish")
        data = bytearray()
        total = 0
        for px, count in runs:
            total += count
            data += px.to_bytes(2, "little") * count
        if total != w * h:
            raise SystemExit(f"pixel count {total} != {w}x{h}")
        return w, h, bytes(data)


def write_png(path: Path, w: int, h: int, raw: bytes, scale: int) -> None:
    img = Image.frombytes("RGB", (w, h), rgb888(raw))
    if scale != 1:
        img = img.resize((w * scale, h * scale), Image.NEAREST)
    img.save(path)


def rgb888(raw: bytes) -> bytes:
    out = bytearray()
    for i in range(0, len(raw), 2):
        px = raw[i] | (raw[i + 1] << 8)
        r = (px >> 11) & 0x1F
        g = (px >> 5) & 0x3F
        b = px & 0x1F
        out += bytes((r * 255 // 31, g * 255 // 63, b * 255 // 31))
    return bytes(out)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--out")
    ap.add_argument("--scale", type=int, default=2)
    ap.add_argument("--tool")
    ap.add_argument("--key", action="append", default=[])
    ap.add_argument("--tap", nargs=2, type=int)
    ap.add_argument("--raw")
    ap.add_argument("command", choices=["info", "home", "snap", "ping", "tool", "key", "tap"])
    args = ap.parse_args()

    p = Probe(args.port, args.baud)
    try:
        if args.command == "ping":
            print(p.cmd("UI PING"))
        elif args.command == "info":
            print(p.cmd("UI INFO"))
        elif args.command == "home":
            print(p.cmd("UI HOME"))
        elif args.command == "tool":
            if not args.tool:
                raise SystemExit("--tool <id> required")
            print(p.cmd(f"UI TOOL {args.tool}"))
        elif args.command == "key":
            if not args.key:
                raise SystemExit("--key <UP|DOWN|LEFT|RIGHT|SELECT> required")
            for k in args.key:
                print(p.cmd(f"UI KEY {k.upper()}"))
        elif args.command == "tap":
            if not args.tap:
                raise SystemExit("--tap x y required")
            print(p.cmd(f"UI TAP {args.tap[0]} {args.tap[1]}"))
        elif args.command == "snap":
            if args.tool:
                print(p.cmd(f"UI TOOL {args.tool}"))
            w, h, raw = p.snap()
            if args.raw:
                Path(args.raw).write_bytes(raw)
            out = Path(args.out or "div-screen.png")
            write_png(out, w, h, raw, args.scale)
            print(f"OK {w}x{h} -> {out}")
    finally:
        p.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
