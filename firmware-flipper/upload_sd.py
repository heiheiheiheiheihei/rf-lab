#!/usr/bin/env python3
"""Push a Flipper SD-card tree to an ESP32-DIV V2 over the CP2102 UART link.

Requires the esp32div board build that includes esp32div_sd_upload.c.
Protocol (921600 8N1, raw-DEFLATE blocks, CRC16-framed, ACK per frame) is
implemented on the device in components/furi_hal/esp32div_sd_upload.c.
"""

import argparse
import struct
import sys
import time
import zlib
import zipfile
from pathlib import Path

try:
    import serial
except ImportError:
    sys.exit("error: pyserial not installed (use the IDF python env)")

MAGIC = bytes([0xA5, 0x5A, 0x42, 0x59])
CMD_BEGIN = 1
CMD_DATA = 2
CMD_END = 3
CMD_QUERY = 4
CMD_SESSION_END = 5
ACK_TYPE = 0x81
FRAME_MAX_PAYLOAD = 4200
BLOCK_RAW_MAX = 4096

ST_NAMES = {
    0: "ok",
    1: "io",
    2: "param",
    3: "decompress",
    4: "state",
    5: "nomem",
    6: "not_ready",
    7: "size_mismatch",
    8: "frame",
}


def crc16(data: bytes, crc: int = 0xFFFF) -> int:
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc


def pack_frame(ftype: int, payload: bytes) -> bytes:
    hdr = struct.pack("<BH", ftype, len(payload))
    crc = crc16(hdr + payload)
    return MAGIC + hdr + payload + struct.pack("<H", crc)


class Link:
    def __init__(self, port: str, reset: bool, boot_wait: float, verbose: bool = False):
        self.ser = serial.Serial(port, 115200, timeout=0.003, write_timeout=10)
        self.verbose = verbose
        self.buf = bytearray()
        if reset:
            self.ser.dtr = False
            self.ser.rts = True
            time.sleep(0.2)
            self.ser.dtr = True
            time.sleep(boot_wait)
        self.ser.reset_input_buffer()
        self.ser.write(b"SDUP\n")
        self.ser.flush()
        time.sleep(0.02)
        self.ser.baudrate = 460800
        self.wait_ready(8.0)

    def wait_ready(self, timeout: float) -> None:
        deadline = time.time() + timeout
        raw = bytearray()
        while time.time() < deadline:
            raw += self.ser.read(256)
            if b"SDUP:READY:460800" in raw:
                self.buf.clear()
                return
        raise RuntimeError(f"device did not answer SDUP handshake: {bytes(raw[-120:])!r}")

    def send(self, ftype: int, payload: bytes) -> None:
        self.ser.write(pack_frame(ftype, payload))
        self.ser.flush()

    def _read_exact(self, n: int, timeout: float) -> bytes:
        deadline = time.time() + timeout
        out = bytearray()
        while len(out) < n and time.time() < deadline:
            chunk = self.ser.read(n - len(out))
            if chunk:
                out += chunk
        if len(out) < n:
            raise RuntimeError(f"timeout reading {n} bytes (got {len(out)})")
        return bytes(out)

    def recv_ack(self, timeout: float = 15.0):
        deadline = time.time() + timeout
        while True:
            # scan buffer for magic
            idx = self.buf.find(MAGIC)
            if idx < 0:
                # keep last 3 bytes for magic split across reads
                if len(self.buf) > 3:
                    del self.buf[:-3]
            else:
                if idx:
                    del self.buf[:idx]
                if len(self.buf) >= 7:
                    ftype, plen = struct.unpack("<BH", self.buf[4:7])
                    if ftype != ACK_TYPE or plen > FRAME_MAX_PAYLOAD:
                        del self.buf[:1]
                        continue
                    total = 7 + plen + 2
                    if len(self.buf) >= total:
                        hdr = bytes(self.buf[4:7])
                        payload = bytes(self.buf[7 : 7 + plen])
                        got_crc = struct.unpack("<H", self.buf[7 + plen : total])[0]
                        if crc16(hdr + payload) != got_crc:
                            del self.buf[:1]
                            continue
                        del self.buf[:total]
                        status = payload[0] if payload else 0xFF
                        return status, payload[1:]
            if time.time() > deadline:
                raise RuntimeError("timeout waiting for ACK frame")
            chunk = self.ser.read(256)
            if chunk:
                self.buf += chunk

    def request(self, ftype: int, payload: bytes, timeout: float = 15.0, retries: int = 8):
        while True:
            self.send(ftype, payload)
            status, extra = self.recv_ack(timeout)
            if status == 8 and retries > 0:
                retries -= 1
                continue
            return status, extra

    def close(self, end_session: bool = True) -> None:
        try:
            if end_session:
                self.request(CMD_SESSION_END, b"", timeout=5.0)
        except Exception:
            pass
        time.sleep(0.15)
        self.ser.close()


def check_ack(status: int, extra: bytes, what: str) -> None:
    if status != 0:
        eno = extra[0] if extra else None
        raise RuntimeError(
            f"{what}: device status {status} ({ST_NAMES.get(status, '?')})"
            + (f" err={eno}" if eno is not None else "")
        )


def compress_blocks(data: bytes):
    for off in range(0, len(data), BLOCK_RAW_MAX):
        raw = data[off : off + BLOCK_RAW_MAX]
        co = zlib.compressobj(9, zlib.DEFLATED, -15)
        comp = co.compress(raw) + co.flush()
        yield raw, comp


def send_file(link: Link, zip_path: str, data: bytes, force: bool, skip: bool) -> bool:
    size = len(data)
    path = "/ext/" + zip_path
    path_b = path.encode("utf-8")
    if len(path_b) >= 255:
        raise RuntimeError(f"path too long ({len(path_b)}): {path}")
    if skip and not force:
        status, extra = link.request(CMD_QUERY, struct.pack("<H", len(path_b)) + path_b)
        check_ack(status, extra, f"query {path}")
        if len(extra) >= 5:
            exists = extra[0]
            remote_size = struct.unpack("<I", extra[1:5])[0]
            if exists and remote_size == size:
                return False
    begin = struct.pack("<H", len(path_b)) + struct.pack("<I", size) + path_b
    status, extra = link.request(CMD_BEGIN, begin)
    check_ack(status, extra, f"begin {path}")
    for raw, comp in compress_blocks(data):
        payload = struct.pack("<H", len(raw)) + comp
        status, extra = link.request(CMD_DATA, payload, timeout=20.0)
        check_ack(status, extra, f"data {path}")
    status, extra = link.request(CMD_END, b"", timeout=20.0)
    check_ack(status, extra, f"end {path}")
    if len(extra) >= 8:
        remote_crc, remote_total = struct.unpack("<II", extra[:8])
        local_crc = zlib.crc32(data) & 0xFFFFFFFF
        if remote_total != size or remote_crc != local_crc:
            raise RuntimeError(
                f"verify {path}: crc {remote_crc:08x} != {local_crc:08x} or size {remote_total} != {size}"
            )
    else:
        raise RuntimeError(f"end {path}: short ACK payload {len(extra)}")
    return True


def main() -> int:
    here = Path(__file__).resolve().parent
    # Artifacts live under ~/DSH/Dev/rf-lab/div-flipper-artifacts; also
    # accept the pre-reorg ~/DSH/Dev location.
    zip_candidates = [
        here.parents[1] / "div-flipper-artifacts" / "sdcard.zip",
        here.parents[2] / "div-flipper-artifacts" / "sdcard.zip",
    ]
    default_zip = next((p for p in zip_candidates if p.exists()), zip_candidates[0])
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--zip", default=str(default_zip))
    ap.add_argument("--only", action="append", default=[], help="zip member prefix to send (repeatable)")
    ap.add_argument("--exclude", action="append", default=[], help="zip member prefix to skip (repeatable)")
    ap.add_argument("--force", action="store_true", help="do not skip files already present with same size")
    ap.add_argument("--no-query", action="store_true", help="skip the per-file QUERY check")
    ap.add_argument("--no-reset", action="store_true", help="do not reset the board before handshake")
    ap.add_argument("--boot-wait", type=float, default=4.5)
    args = ap.parse_args()

    zpath = Path(args.zip)
    if not zpath.is_file():
        sys.exit(f"error: zip not found: {zpath}")

    zf = zipfile.ZipFile(zpath)
    members = []
    for info in zf.infolist():
        if info.is_dir():
            continue
        name = info.filename.replace("\\", "/")
        if name.startswith("/") or ".." in name.split("/"):
            print(f"skip unsafe path: {name}")
            continue
        if args.only and not any(name.startswith(p) for p in args.only):
            continue
        if any(name.startswith(p) for p in args.exclude):
            continue
        members.append((name, info))
    if not members:
        print("no matching files")
        return 0
    total_bytes = sum(i.file_size for _, i in members)
    print(f"{len(members)} files, {total_bytes} bytes uncompressed from {zpath.name}")

    link = Link(args.port, reset=not args.no_reset, boot_wait=args.boot_wait)
    sent = skipped = 0
    t0 = time.time()
    next_report = t0 + 5.0
    try:
        for idx, (name, info) in enumerate(members, 1):
            data = zf.read(info)
            did = send_file(link, name, data, force=args.force, skip=not args.no_query)
            if did:
                sent += 1
            else:
                skipped += 1
            now = time.time()
            if now >= next_report or idx == len(members):
                elapsed = now - t0
                print(
                    f"[{idx}/{len(members)}] sent={sent} skipped={skipped} "
                    f"elapsed={elapsed:.1f}s",
                    flush=True,
                )
                next_report = now + 5.0
    except KeyboardInterrupt:
        print("\ninterrupted")
        link.close(end_session=False)
        return 130
    except Exception as exc:
        print(f"\nERROR: {exc}")
        try:
            link.close(end_session=False)
        except Exception:
            pass
        return 1
    link.close()
    elapsed = time.time() - t0
    print(f"done: sent={sent} skipped={skipped} in {elapsed:.1f}s")
    return 0


if __name__ == "__main__":
    sys.exit(main())
