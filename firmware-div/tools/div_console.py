#!/usr/bin/env python3
"""Talk to the DIV over the USB console in JSON mode (no BLE, no phone, no TFT).

Usage:
    python3 firmware-div/tools/div_console.py --port /dev/ttyUSB0 info
    python3 firmware-div/tools/div_console.py --port /dev/ttyUSB0 cmd subghz.replay capture \
        --param freq=433.92 --param repeat=3 --wait 1
    python3 firmware-div/tools/div_console.py --port /dev/ttyUSB0 cmd subghz.replay replay \
        --param freq=433.92 --arm --wait 2

The device side is `SERIAL JSON` (div_debug.cpp): it parses the same divcore CmdIn
envelope the BLE console uses, so a script sees the same ack/done/err lines that
the Android client does. This replaces TFT screenshots for bench automation.
"""
import argparse, json, sys, time

try:
    import serial
except ImportError:
    sys.exit("pyserial missing")


class Console:
    def __init__(self, port, baud=115200):
        self.s = serial.Serial(port, baud, timeout=0.2)
        self.s.reset_input_buffer()
        time.sleep(0.3)
        self.s.read(4096)
        self.s.write(b"SERIAL JSON\n")
        self.s.flush()
        self.hello = self.drain(0.6)

    def drain(self, seconds):
        out, end = [], time.time() + seconds
        while time.time() < end:
            ln = self.s.readline()
            if ln:
                txt = ln.decode("utf-8", "replace").strip()
                if txt:
                    out.append(txt)
        return out

    def cmd(self, tool, action, params=None, arm=False, confirm=None, cseq=1, wait=1.5):
        env = {"t": "cmd", "cseq": cseq, "tool": tool, "action": action}
        if params:
            env["params"] = params
        if arm:
            env["arm"] = 1
            env["confirm"] = confirm or action
        self.s.write((json.dumps(env) + "\n").encode())
        self.s.flush()
        return [l for l in self.drain(wait) if l.startswith("{")]

    def close(self):
        self.s.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--baud", type=int, default=115200)
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("info")
    c = sub.add_parser("cmd")
    c.add_argument("tool")
    c.add_argument("action")
    c.add_argument("--param", action="append", default=[], metavar="K=V")
    c.add_argument("--arm", action="store_true")
    c.add_argument("--cseq", type=int, default=1)
    c.add_argument("--wait", type=float, default=1.5)

    a = ap.parse_args()
    con = Console(a.port, a.baud)
    try:
        print("\n".join(con.hello))
        if a.cmd == "info":
            return 0
        params = {}
        for kv in a.param:
            k, _, v = kv.partition("=")
            try:
                params[k] = float(v) if "." in v else int(v)
            except ValueError:
                params[k] = v
        for line in con.cmd(a.tool, a.action, params, a.arm, cseq=a.cseq, wait=a.wait):
            print(line)
        for line in con.drain(0.8):
            if line.startswith("{"):
                print(line)
    finally:
        con.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
