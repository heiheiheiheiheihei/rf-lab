#!/usr/bin/env python3
"""Automated soak test for the ESP32-DIV Flipper32 port.

Drives the device over qFlipper RPC (native USB) while capturing the CP2102
UART0 console log. Repeatedly launches/exits every built app, opens the main
and lock menus, captures screen frames, pings the RPC service and records the
heap watermark lines from the firmware loader.

Usage:
  python3 device_soak.py --duration 1800 --serial 80:45:6B:43:C1:E4 \
      --log /tmp/soak30.log --json /tmp/soak30.json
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

from div_rpc import Rpc, save_frame_png  # noqa: E402

try:
    import serial
except ImportError:
    serial = None

APPS = [
    ("subghz", "subghz"),
    ("infrared", "infrared"),
    ("nrf24", "nrf24"),
    ("ble_spam", "ble_spam"),
    ("bad_usb", "bad_usb"),
    ("clock", "clock"),
    ("archive", "archive"),
    ("about", "about"),
    ("bt_settings", "bt_settings"),
    ("spoofing_settings", "spoofing_settings"),
    ("passport", "passport"),
    ("power_settings", "power_settings"),
    ("storage_settings", "storage_settings"),
    ("desktop_settings", "desktop_settings"),
    ("notification_settings", "notification_settings"),
    ("interface_settings", "interface_settings"),
    ("js_app", "js_app"),
    ("ota_updater", "ota_updater"),
]

ANSI_RE = re.compile(r"\x1b\[[0-9;]*m")
START_RE = re.compile(
    r"\[Loader\] Starting (.+?) \(stack=(\d+), free=(\d+), largest=(\d+)\)")
STOP_RE = re.compile(r"Application stopped\. Free heap: (\d+), min=(\d+)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--duration", type=int, default=1800, help="soak seconds")
    ap.add_argument("--serial", default="80:45:6B:43:C1:E4")
    ap.add_argument("--uart", default="/dev/ttyUSB0")
    ap.add_argument("--log", default="/tmp/div_soak.log")
    ap.add_argument("--json", default="/tmp/div_soak.json")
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
                d = uart.read(4096)
            except Exception:
                return
            if d:
                with uart_lock:
                    uart_log.extend(d)

    if uart is not None:
        threading.Thread(target=uart_reader, daemon=True).start()
        time.sleep(3.5)  # let the board finish rebooting on UART open

    r = Rpc("auto", serial_no=args.serial)
    r.connect()
    assert r.ping() == b"ping"
    time.sleep(0.8)

    # Start from an unlocked desktop.
    for _ in range(4):
        if not r.app_lock_status():
            break
        r.tap("BACK")
        time.sleep(0.4)
    assert not r.app_lock_status(), "device did not return to desktop"

    t0 = time.time()
    deadline = t0 + args.duration
    stats = {
        "duration_requested_s": args.duration,
        "start": time.strftime("%Y-%m-%d %H:%M:%S"),
        "iterations": 0,
        "app_launches": 0,
        "app_cycles": {},
        "rpc_failures": [],
        "short_captures": 0,
        "menu_checks": 0,
        "min_stop_free": None,
        "min_start_free": None,
        "first_start_free": None,
        "last_stop_free": None,
        "errors": [],
        "timeline_tail": [],
    }

    app_index = 0
    iteration = 0
    try:
        while time.time() < deadline:
            iteration += 1
            stats["iterations"] = iteration
            now = time.strftime("%Y-%m-%d %H:%M:%S")
            with uart_lock:
                mark = len(uart_log)
            try:
                if r.ping() != b"ping":
                    raise RuntimeError("bad ping response")
            except Exception as e:  # noqa: BLE001
                stats["rpc_failures"].append({"t": now, "what": "ping", "error": repr(e)})
                raise

            # Two app launch/exit cycles per iteration, rotating through APPS.
            for _ in range(2):
                name, path = APPS[app_index % len(APPS)]
                app_index += 1
                st = r.app_start(path)
                time.sleep(2.0)
                locked = r.app_lock_status()
                if st != 0 or not locked:
                    stats["rpc_failures"].append(
                        {"t": now, "what": f"start {name}", "status": st, "locked": locked})
                try:
                    data, orient = r.capture(wait=0.15, timeout=2.0)
                    if len(data) < 1024:
                        stats["short_captures"] += 1
                except Exception as e:  # noqa: BLE001
                    stats["short_captures"] += 1
                    stats["rpc_failures"].append(
                        {"t": now, "what": f"capture {name}", "error": repr(e)})
                r.tap("BACK")
                time.sleep(0.7)
                if r.app_lock_status():
                    r.tap("BACK")
                    time.sleep(0.5)
                if r.app_lock_status():
                    stats["rpc_failures"].append(
                        {"t": now, "what": f"exit {name}", "error": "still locked"})
                with uart_lock:
                    chunk = ANSI_RE.sub(
                        "", bytes(uart_log[mark:]).decode("utf-8", "replace"))
                    mark = len(uart_log)
                m = START_RE.search(chunk)
                if m:
                    free = int(m.group(3))
                    stats["min_start_free"] = (
                        free if stats["min_start_free"] is None
                        else min(stats["min_start_free"], free))
                    if stats["first_start_free"] is None:
                        stats["first_start_free"] = free
                m = STOP_RE.search(chunk)
                if m:
                    free = int(m.group(1))
                    stats["last_stop_free"] = free
                    stats["min_stop_free"] = (
                        free if stats["min_stop_free"] is None
                        else min(stats["min_stop_free"], free))
                stats["app_launches"] += 1
                stats["app_cycles"][name] = stats["app_cycles"].get(name, 0) + 1

            # Every 4th iteration: main menu + lock menu + desktop capture.
            if iteration % 4 == 0:
                try:
                    r.tap("OK")
                    time.sleep(0.4)
                    r.capture(wait=0.15, timeout=2.0)
                    for _ in range(3):
                        r.tap("DOWN")
                        time.sleep(0.1)
                    r.capture(wait=0.15, timeout=2.0)
                    r.tap("BACK")
                    time.sleep(0.4)
                    r.tap("UP")
                    time.sleep(0.4)
                    r.capture(wait=0.15, timeout=2.0)
                    r.tap("BACK")
                    time.sleep(0.4)
                    r.capture(wait=0.15, timeout=2.0)
                    stats["menu_checks"] += 1
                except Exception as e:  # noqa: BLE001
                    stats["rpc_failures"].append(
                        {"t": now, "what": "menu", "error": repr(e)})

            if iteration % 10 == 0:
                stats["timeline_tail"].append({
                    "iter": iteration,
                    "elapsed_s": round(time.time() - t0, 1),
                    "min_start_free": stats["min_start_free"],
                    "min_stop_free": stats["min_stop_free"],
                    "last_stop_free": stats["last_stop_free"],
                    "failures": len(stats["rpc_failures"]),
                })
                stats["timeline_tail"] = stats["timeline_tail"][-20:]

            time.sleep(1.0)

        # Final health check + screenshot.
        try:
            stats["final_ping"] = r.ping().decode()
            data, orient = r.capture(wait=0.2, timeout=2.5)
            save_frame_png(data, orient, "/tmp/soak_end.png")
        except Exception as e:  # noqa: BLE001
            stats["rpc_failures"].append({"t": "end", "what": "final", "error": repr(e)})
    finally:
        stats["elapsed_s"] = round(time.time() - t0, 1)
        stats["end"] = time.strftime("%Y-%m-%d %H:%M:%S")
        try:
            with uart_lock:
                text = ANSI_RE.sub("", bytes(uart_log).decode("utf-8", "replace"))
            Path(args.log).write_text(text)
            errs = []
            for line in text.splitlines():
                if any(k in line for k in (
                        "Guru Meditation", "panic", "Backtrace:",
                        "Task watchdog", "assert failed", "Out of Memory")):
                    errs.append(line.strip())
            stats["errors"] = errs[-50:]
            stats["error_count"] = len(errs)
        except Exception as e:  # noqa: BLE001
            stats["errors"] = [f"log parse: {e!r}"]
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


if __name__ == "__main__":
    main()
