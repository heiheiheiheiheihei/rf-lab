#!/usr/bin/env python3
"""Focused JS Runner teardown stress test for the ESP32-DIV Flipper32 port.

Regression for the GUI use-after-free that crashed the first 30 min soak:
`js_app_free()` freed its console view before removing it from the view
dispatcher, so a concurrent GUI redraw could draw a freed view. This script
rapidly opens/closes the JS Runner file browser (with occasional screen
captures) and verifies every cycle returns to the desktop without a panic.

Usage:
  python3 device_js_stress.py --cycles 80 --serial 80:45:6B:43:C1:E4 \
      --log /tmp/js_stress.log --json /tmp/js_stress.json
"""
import argparse
import json
import re
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from div_rpc import Rpc  # noqa: E402

try:
    import serial
except ImportError:
    serial = None

ANSI_RE = re.compile(r"\x1b\[[0-9;]*m")
ERROR_KEYS = ("Guru Meditation", "panic", "Backtrace:", "ViewPort lockup")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cycles", type=int, default=80)
    ap.add_argument("--serial", default="80:45:6B:43:C1:E4")
    ap.add_argument("--uart", default="/dev/ttyUSB0")
    ap.add_argument("--log", default="/tmp/js_stress.log")
    ap.add_argument("--json", default="/tmp/js_stress.json")
    args = ap.parse_args()

    uart_log = bytearray()
    uart_lock = threading.Lock()
    uart = None
    if serial is not None:
        uart = serial.Serial(args.uart, 115200, timeout=0.05)
        uart.dtr = False
        uart.rts = False

    def uart_reader():
        while True:
            try:
                data = uart.read(4096)
            except Exception:
                return
            if data:
                with uart_lock:
                    uart_log.extend(data)

    if uart is not None:
        threading.Thread(target=uart_reader, daemon=True).start()
        time.sleep(3.5)  # let the board finish rebooting on UART open

    r = Rpc("auto", serial_no=args.serial)
    r.connect()
    assert r.ping() == b"ping"
    time.sleep(0.8)
    for _ in range(4):
        if not r.app_lock_status():
            break
        r.tap("BACK")
        time.sleep(0.4)
    assert not r.app_lock_status(), "device did not return to desktop"

    t0 = time.time()
    stats = {
        "cycles_requested": args.cycles,
        "start": time.strftime("%Y-%m-%d %H:%M:%S"),
        "cycles_done": 0,
        "browser_closed": 0,
        "captures": 0,
        "failures": [],
        "errors": [],
        "elapsed_s": None,
    }
    try:
        for i in range(args.cycles):
            st = r.app_start("js_app")
            time.sleep(1.2)
            locked = r.app_lock_status()
            if i % 3 == 0:
                r.capture(wait=0.1, timeout=1.5)
                stats["captures"] += 1
            r.tap("DOWN")
            time.sleep(0.05)
            r.tap("UP")
            time.sleep(0.05)
            r.tap("BACK")
            time.sleep(0.45)
            if r.app_lock_status():
                time.sleep(0.4)
            if r.app_lock_status():
                r.tap("BACK")
                time.sleep(0.5)
            locked_after = r.app_lock_status()
            if st != 0 or not locked or locked_after:
                stats["failures"].append(
                    {
                        "cycle": i,
                        "app_start_status": st,
                        "locked_open": locked,
                        "locked_after_back": locked_after,
                    }
                )
            stats["cycles_done"] = i + 1
            with uart_lock:
                text = ANSI_RE.sub(
                    "", bytes(uart_log).decode("utf-8", "replace"))
            stats["browser_closed"] = text.count("[DFB] end")
            if (i + 1) % 10 == 0 or stats["failures"]:
                print(
                    f"cycle {i + 1}/{args.cycles} t={time.time() - t0:.1f}s "
                    f"failures={len(stats['failures'])} ping={r.ping()!r}",
                    flush=True,
                )
            if any(key in text for key in ERROR_KEYS):
                break
            if stats["failures"]:
                break
        stats["final_ping"] = r.ping().decode()
    finally:
        stats["elapsed_s"] = round(time.time() - t0, 1)
        stats["end"] = time.strftime("%Y-%m-%d %H:%M:%S")
        with uart_lock:
            text = ANSI_RE.sub("", bytes(uart_log).decode("utf-8", "replace"))
        Path(args.log).write_text(text)
        stats["errors"] = [
            line.strip()
            for line in text.splitlines()
            if any(key in line for key in ERROR_KEYS)
        ][-20:]
        try:
            r.close()
        except Exception:
            pass
        if uart is not None:
            try:
                uart.close()
            except Exception:
                pass
        Path(args.json).write_text(json.dumps(stats, indent=2))
        print(json.dumps(stats, indent=2))
        if stats["failures"] or stats["errors"]:
            sys.exit(1)


if __name__ == "__main__":
    main()
