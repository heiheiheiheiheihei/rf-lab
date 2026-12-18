#!/usr/bin/env python3
"""Push a DIV app image over the USB console (serial OTA).

The device writes the image to the inactive OTA slot, checks SHA-256 and the
ESP image header, flips the boot partition and reboots. No esptool and no
16 MiB backup dance for routine updates; `div_flash.py` remains the recovery /
factory-restore path.

Usage:
    python3 firmware-div/tools/div_serial_ota.py --port /dev/ttyUSB0 \\
        --bin firmware-div/.pio/build/div/firmware.bin [--baud 460800]

Protocol (device side, div_ota.cpp):
    OTA BEGIN <size> <sha256hex>   -> [ota] ready size=.. slot=ota_0|ota_1
    OTA D <base64, 128 bytes>      -> [ota] ok <written>
    OTA END                        -> [ota] verify ok slot=..
    OTA ABORT                      -> [ota] aborted
    OTA STATUS                     -> [ota] state=.. written=.. total=..
"""
import argparse
import base64
import hashlib
import pathlib
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("pyserial missing")


class Ota:
    def __init__(self, port, baud):
        # Small timeout: read(4096) returns when the timeout expires if fewer
        # than 4096 bytes arrived, so a 0.2 s timeout cost a full 0.2 s per
        # 512-byte chunk (measured 261 ms/chunk vs 82 ms at timeout=0.02).
        self.s = serial.Serial(port, 115200, timeout=0.02)
        self.s.reset_input_buffer()
        time.sleep(0.4)
        self.s.read(4096)
        if baud and baud != 115200:
            self.send("BAUD %d" % baud)
            if self._wait("[baud] ok", 2.0):
                self.s.baudrate = baud
            else:
                # The device may already be at the requested baud (an earlier run
                # switched it and never rebooted). Probe there before giving up.
                self.s.close()
                self.s = serial.Serial(port, baud, timeout=0.02)
                self.s.reset_input_buffer()
                time.sleep(0.2)
                self.s.write(b"\n")  # flush a partial line left by the mis-bauded probe
                self.s.flush()
                time.sleep(0.1)
                self.send("OTA STATUS")
                if "[ota]" not in self._wait("[ota]", 2.0):
                    sys.exit("device did not accept baud %d (reset the board)" % baud)
            time.sleep(0.2)
            self.s.reset_input_buffer()
        self.baud = baud or 115200

    def send(self, line):
        self.s.write((line + "\n").encode())
        self.s.flush()

    def _wait(self, needle, timeout):
        end = time.time() + timeout
        buf = b""
        while time.time() < end:
            chunk = self.s.read(4096)
            if chunk:
                buf += chunk
                if needle.encode() in buf:
                    return buf.decode("utf-8", "replace")
            else:
                time.sleep(0.002)
        return ""

    def begin(self, size, sha):
        # A previous run may have been interrupted mid-session: clear it first.
        self.send("OTA ABORT")
        self._wait("[ota] aborted", 1.0)
        self.send("OTA BEGIN %d %s" % (size, sha))
        out = self._wait("[ota] ready", 3.0)
        if not out:
            sys.exit("device did not arm OTA (is the image a DIV build?)")
        print(out.strip().splitlines()[-1])
        return out

    def chunks(self, blobs):
        """Send a window of chunks, then wait for one ack per chunk."""
        for b in blobs:
            self.send("OTA D " + base64.b64encode(b).decode())
        got = 0
        buf = b""
        end = time.time() + 8.0
        while got < len(blobs) and time.time() < end:
            c = self.s.read(4096)
            if not c:
                continue
            buf += c
            while b"\n" in buf:
                ln, _, buf = buf.partition(b"\n")
                s = ln.decode("utf-8", "replace").strip()
                if s.startswith("[ota] err"):
                    sys.exit(s)
                if s.startswith("[ota] ok"):
                    got += 1
        if got < len(blobs):
            sys.exit("OTA window failed: %d/%d acks" % (got, len(blobs)))

    def end(self):
        self.send("OTA END")
        out = self._wait("[ota] verify", 5.0)
        if not out:
            sys.exit("device did not answer OTA END")
        print(out.strip())
        if "verify ok" not in out:
            sys.exit("OTA verify failed")
        return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--bin", required=True)
    ap.add_argument("--baud", type=int, default=460800)
    ap.add_argument("--chunk", type=int, default=4096)
    ap.add_argument("--window", type=int, default=1)
    a = ap.parse_args()

    blob = pathlib.Path(a.bin).read_bytes()
    sha = hashlib.sha256(blob).hexdigest()
    print("image %s: %d bytes sha256=%s" % (a.bin, len(blob), sha))
    if len(blob) < 1024:
        sys.exit("refusing tiny image")

    o = Ota(a.port, a.baud)
    print("port %s baud %d" % (a.port, o.baud))
    o.begin(len(blob), sha)
    t0 = time.time()
    n = 0
    win = max(1, a.window)
    for off in range(0, len(blob), a.chunk * win):
        blobs = [blob[p:p + a.chunk] for p in range(off, min(off + a.chunk * win, len(blob)), a.chunk)]
        o.chunks(blobs)
        n += 1
        if n % 20 == 0:
            pct = 100.0 * min(off + a.chunk, len(blob)) / len(blob)
            print("  %5.1f%%  %d bytes  %.1fs" % (pct, min(off + a.chunk, len(blob)),
                                                  time.time() - t0))
    o.end()
    print("OTA done in %.1fs; device is rebooting from the other slot" % (time.time() - t0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
