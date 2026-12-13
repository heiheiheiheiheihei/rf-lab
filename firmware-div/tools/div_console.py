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
import argparse, json, pathlib, sys, time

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
        # The DIV only prints job events while its SERIAL JSON mode is on, and
        # that mode does not survive a reboot: a session that sends JSON
        # commands without enabling it gets acks but never a done (measured
        # 2026-12-12: every capture looked like it hung after a flash).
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


def soak(con, a):
    """Capture/stop cycles over serial: the soak that used to need a held phone."""
    import statistics
    heaps, pulses, fails = [], [], 0
    t0 = time.time()
    for i in range(a.cycles):
        con.cmd("subghz.replay", "capture", {"freq": a.freq, "repeat": 3},
                cseq=2 * i + 1, wait=a.on)
        ev = con.cmd("subghz.replay", "stop", None, cseq=2 * i + 2, wait=1.6)
        done = [e for e in ev if '"done"' in e or '"err"' in e]
        if not done or '"ok":1' not in done[0]:
            fails += 1
        for e in done:
            try:
                data = json.loads(e).get("data", {})
                if "pulses" in data:
                    pulses.append(data["pulses"])
            except json.JSONDecodeError:
                pass
        con.s.write(b"BLE INFO\n"); con.s.flush()
        for line in con.drain(0.3):
            if line.startswith("BLE"):
                m = line.split("heap=")
                if len(m) == 2:
                    heaps.append(int(m[1]))
    span = time.time() - t0
    print(f"cycles={a.cycles} fails={fails} span={span:.1f}s")
    if pulses:
        print(f"pulses min/med/max = {min(pulses)}/{statistics.median(pulses)}/{max(pulses)}")
    if heaps:
        print(f"heap min/max/delta = {min(heaps)}/{max(heaps)}/{max(heaps) - min(heaps)}")
    return 0 if fails == 0 else 1


def run_script(con, path):
    """Scenario file: one JSON object per line, same envelope the BLE client sends.

    Lines starting with # are comments; a line may carry an extra "wait" field
    (seconds) that is not sent to the device. Prints a markdown-ready block so a
    bench run can be pasted into docs/evidence without retyping numbers.
    """
    rows = []
    for raw in pathlib.Path(path).read_text().splitlines():
        raw = raw.strip()
        if not raw or raw.startswith("#"):
            continue
        env = json.loads(raw)
        wait = float(env.pop("wait", 1.5))
        note = env.pop("note", "")
        out = con.cmd(env.get("tool", ""), env.get("action", ""), env.get("params"),
                      bool(env.get("arm")), env.get("confirm"),
                      cseq=env.get("cseq", 1), wait=wait)
        rows.append((note or f'{env.get("tool")} {env.get("action")}', out))
    print("| step | result |")
    print("|---|---|")
    for note, out in rows:
        done = [o for o in out if '"done"' in o or '"err"' in o]
        pick = done[0] if done else next((o for o in out if '"ack"' in o), "")
        try:
            j = json.loads(pick) if pick else {}
        except json.JSONDecodeError:
            j = {}
        cell = j.get("line") or (f'ok={j.get("ok")} code={j.get("code")}'
                                 if "code" in j else "") or "(no reply)"
        print(f"| {note} | {str(cell)[:110]} |")
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--baud", type=int, default=115200)
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("info")
    sub.add_parser("probe")
    sub.add_parser("kick")
    sk = sub.add_parser("soak")
    sk.add_argument("--cycles", type=int, default=20)
    sk.add_argument("--freq", type=float, default=433.92)
    sk.add_argument("--on", type=float, default=0.8)
    sc = sub.add_parser("script")
    sc.add_argument("file")
    c = sub.add_parser("cmd")
    c.add_argument("tool")
    c.add_argument("action")
    c.add_argument("--param", action="append", default=[], metavar="K=V")
    c.add_argument("--arm", action="store_true")
    c.add_argument("--confirm", default=None,
                   help="confirm string for danger>=1 tools (e.g. 'replay')")
    c.add_argument("--cseq", type=int, default=1)
    c.add_argument("--wait", type=float, default=1.5)

    a = ap.parse_args()
    con = Console(a.port, a.baud)
    try:
        print("\n".join(con.hello))
        if a.cmd == "info":
            return 0
        if a.cmd == "probe":
            con.s.write(b"SUBGHZ PROBE\n"); con.s.flush()
            print("\n".join(l for l in con.drain(0.8) if l.startswith("[sg]")))
            return 0
        if a.cmd == "kick":
            con.s.write(b"SUBGHZ KICK\n"); con.s.flush()
            print("\n".join(l for l in con.drain(0.8) if l.startswith("[sg]")))
            return 0
        if a.cmd == "soak":
            return soak(con, a)
        if a.cmd == "script":
            return run_script(con, a.file)
        params = {}
        for kv in a.param:
            k, _, v = kv.partition("=")
            try:
                params[k] = float(v) if "." in v else int(v)
            except ValueError:
                params[k] = v
        out = con.cmd(a.tool, a.action, params, a.arm, a.confirm,
                      cseq=a.cseq, wait=a.wait)
        if not out:
            print("(local) no reply: the command failed before reaching the device",
                  file=sys.stderr)
            return 1
        for line in out:
            print(line)
        for line in con.drain(0.8):
            if line.startswith("{"):
                print(line)
    finally:
        con.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
