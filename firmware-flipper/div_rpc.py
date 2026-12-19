#!/usr/bin/env python3
"""Minimal Flipper RPC client for the ESP32-DIV Flipper32 port over USB CDC.

Implements the subset needed for bench bring-up/testing without google.protobuf:
  * qFlipper CLI handshake ("start_rpc_session")
  * protobuf wire encode/decode for PB_Main
  * system ping / device info / reboot, app start, storage list/read,
    GUI screen stream (128x64 canvas frames) and input event injection.
"""
import sys, time, argparse, struct, zlib, os
import serial

# PB_Main content tags
TAG_EMPTY = 4
TAG_PING_REQ = 5
TAG_PING_RESP = 6
TAG_STORAGE_LIST_REQ = 7
TAG_STORAGE_LIST_RESP = 8
TAG_STORAGE_READ_REQ = 9
TAG_STORAGE_READ_RESP = 10
TAG_APP_START_REQ = 16
TAG_APP_LOCK_STATUS_REQ = 17
TAG_APP_LOCK_STATUS_RESP = 18
TAG_GUI_START_STREAM_REQ = 20
TAG_GUI_STOP_STREAM_REQ = 21
TAG_GUI_SCREEN_FRAME = 22
TAG_GUI_SEND_INPUT_REQ = 23
TAG_STORAGE_STAT_REQ = 24
TAG_STORAGE_STAT_RESP = 25
TAG_STORAGE_INFO_REQ = 28
TAG_STORAGE_INFO_RESP = 29
TAG_SYSTEM_REBOOT_REQ = 31
TAG_SYSTEM_DEVICE_INFO_REQ = 32
TAG_SYSTEM_DEVICE_INFO_RESP = 33
TAG_SYSTEM_GET_DATETIME_REQ = 35
TAG_SYSTEM_GET_DATETIME_RESP = 36
TAG_SYSTEM_PROTOBUF_VERSION_REQ = 39
TAG_SYSTEM_PROTOBUF_VERSION_RESP = 40
TAG_SYSTEM_POWER_INFO_REQ = 44
TAG_SYSTEM_POWER_INFO_RESP = 45
TAG_APP_EXIT_REQ = 47
TAG_APP_BUTTON_PRESS = 49
TAG_APP_BUTTON_RELEASE = 50
TAG_APP_STATE_RESP = 58
TAG_DESKTOP_IS_LOCKED_REQ = 66
TAG_DESKTOP_UNLOCK_REQ = 67

KEYS = {"UP": 0, "DOWN": 1, "RIGHT": 2, "LEFT": 3, "OK": 4, "BACK": 5}
TYPES = {"PRESS": 0, "RELEASE": 1, "SHORT": 2, "LONG": 3, "REPEAT": 4}


def enc_varint(n: int) -> bytes:
    if n < 0:
        n &= (1 << 64) - 1
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def dec_varint(buf: bytes, i: int):
    shift = 0
    val = 0
    while True:
        b = buf[i]
        i += 1
        val |= (b & 0x7F) << shift
        if not (b & 0x80):
            return val, i
        shift += 7
        if shift > 70:
            raise ValueError("varint too long")


def f_varint(tag: int, val: int) -> bytes:
    return enc_varint((tag << 3) | 0) + enc_varint(val)


def f_bytes(tag: int, data: bytes) -> bytes:
    if isinstance(data, str):
        data = data.encode("utf-8")
    return enc_varint((tag << 3) | 2) + enc_varint(len(data)) + data


def pb_fields(data: bytes):
    out = []
    i = 0
    while i < len(data):
        key, i = dec_varint(data, i)
        tag, wire = key >> 3, key & 7
        if wire == 0:
            val, i = dec_varint(data, i)
        elif wire == 1:
            val = data[i:i + 8]; i += 8
        elif wire == 2:
            n, i = dec_varint(data, i)
            val = data[i:i + n]; i += n
        elif wire == 5:
            val = data[i:i + 4]; i += 4
        else:
            raise ValueError(f"bad wire type {wire}")
        out.append((tag, wire, val))
    return out


def make_main(cmd_id: int, tag: int, payload: bytes = b"") -> bytes:
    return f_varint(1, cmd_id) + f_bytes(tag, payload)


def parse_main(buf: bytes):
    m = {"cmd_id": 0, "status": 0, "has_next": False, "content_tag": 0, "content": b"", "raw_fields": []}
    for tag, wire, val in pb_fields(buf):
        m["raw_fields"].append((tag, wire, val))
        if tag == 1:
            m["cmd_id"] = val
        elif tag == 2:
            m["status"] = val
        elif tag == 3:
            m["has_next"] = bool(val)
        elif 4 <= tag <= 75:
            m["content_tag"] = tag
            m["content"] = val if wire == 2 else b""
    return m


def decode_screen_frame(payload: bytes):
    data = b""
    orient = 0
    for tag, wire, val in pb_fields(payload):
        if tag == 1 and wire == 2:
            data = val
        elif tag == 2 and wire == 0:
            orient = val
    return data, orient


def decode_device_info(payload: bytes):
    k = v = ""
    for tag, wire, val in pb_fields(payload):
        if tag == 1 and wire == 2:
            k = val.decode("utf-8", "replace")
        elif tag == 2 and wire == 2:
            v = val.decode("utf-8", "replace")
    return k, v


def decode_storage_file(payload: bytes):
    f = {"type": 0, "name": "", "size": 0, "data": b"", "md5": ""}
    for tag, wire, val in pb_fields(payload):
        if tag == 1 and wire == 0:
            f["type"] = val
        elif tag == 2 and wire == 2:
            f["name"] = val.decode("utf-8", "replace")
        elif tag == 3 and wire == 0:
            f["size"] = val
        elif tag == 4 and wire == 2:
            f["data"] = val
        elif tag == 5 and wire == 2:
            f["md5"] = val.decode("utf-8", "replace")
    return f


def decode_storage_list(payload: bytes):
    files = []
    for tag, wire, val in pb_fields(payload):
        if tag == 1 and wire == 2:
            files.append(decode_storage_file(val))
    return files


def decode_ping(payload: bytes):
    for tag, wire, val in pb_fields(payload):
        if tag == 1 and wire == 2:
            return val
    return b""


def decode_storage_info(payload: bytes):
    total = free = 0
    for tag, wire, val in pb_fields(payload):
        if tag == 1:
            total = val
        elif tag == 2:
            free = val
    return total, free


class RpcError(Exception):
    pass


class Rpc:
    def __init__(self, port, baud=115200, verbose=False, serial_no=None):
        self.port = port
        self.baud = baud
        self.serial_no = serial_no or os.environ.get("DIV_RPC_SERIAL")
        self.ser = None
        self.rx = bytearray()
        self.next_id = 1
        self.verbose = verbose
        self.frames = []         # (timestamp, data, orientation)
        self.pending = []        # parsed mains received during waits

    # ---- transport ----
    def _matching_by_id(self):
        import glob
        out = []
        for p in sorted(glob.glob("/dev/serial/by-id/*")):
            b = os.path.basename(p)
            is_usj = "Espressif_USB_JTAG" in b
            is_flipper = "Flipper_Devices" in b or "Flipper_Devices_Inc" in b
            if not (is_usj or is_flipper):
                continue
            # The serial filter selects which USJ device to reset/trigger. The
            # composite qFlipper CDC is unique, so keep it regardless of how
            # its by-id string spells the serial.
            if self.serial_no and is_usj and self.serial_no.lower() not in b.lower():
                continue
            out.append((p, b))
        return out

    def native_port(self):
        for p, b in self._matching_by_id():
            if "Espressif_USB_JTAG" in b or "Flipper_Devices" in b:
                return os.path.realpath(p)
        return None

    def usb_kind(self, port=None):
        matching = self._matching_by_id()
        if not matching:
            return "none"
        p, b = matching[0]
        if self.serial_no and port:
            # A re-enumerated device may still be the composite CDC node.
            try:
                real = os.path.realpath(port)
            except OSError:
                real = port
            for mp, mb in matching:
                if "Espressif_USB_JTAG" in mb and os.path.realpath(mp) == real:
                    return "usj"
                if "Flipper_Devices" in mb:
                    return "flipper"
        if "Espressif_USB_JTAG" in b:
            return "usj"
        if "Flipper_Devices" in b or "Flipper_Devices_Inc" in b:
            return "flipper"
        return "none"

    def _resolve(self):
        p = self.native_port()
        if p:
            self.port = p
        return p

    @staticmethod
    def reset_usj(port, wait=4.0):
        """Reset the chip through the USB-Serial-JTAG CDC line toggles."""
        s = serial.Serial(port, 115200, timeout=0.1, write_timeout=0.3)
        s.dtr = False
        s.rts = True
        time.sleep(0.1)
        s.rts = False
        s.dtr = True
        time.sleep(0.05)
        s.close()
        time.sleep(wait)

    def write_qflipper(self, port, timeout=5.0):
        """Send 'qflipper\n' once over USJ while the desktop timer is awake."""
        try:
            s = serial.Serial(port, 115200, timeout=0.05, write_timeout=0.3)
        except (OSError, serial.SerialException):
            return None
        ack = b""
        try:
            time.sleep(0.1)
            s.write(b"qflipper\n")
            s.flush()
            time.sleep(0.4)
            try:
                d = s.read(128)
                if d:
                    ack += d
            except Exception:
                pass
            deadline = time.time() + timeout
            while time.time() < deadline:
                if self.usb_kind() == "flipper":
                    time.sleep(0.4)
                    try:
                        s.close()
                    except Exception:
                        pass
                    return ack
                time.sleep(0.1)
        except Exception:
            pass
        try:
            s.close()
        except Exception:
            pass
        if self.usb_kind() == "flipper":
            time.sleep(0.4)
            return ack
        return None

    def connect(self, timeout=10.0):
        last = None
        for attempt in range(4):
            try:
                self._resolve()
                kind = self.usb_kind(self.port)
                if kind in ("none", "usj"):
                    if self.verbose:
                        print(f"reset+trigger qflipper over USJ (attempt {attempt})", file=sys.stderr)
                    # Always reset first: a display-idle device stops polling USJ,
                    # and a fresh boot keeps the 100 ms poll timer awake.
                    self.reset_usj(self.native_port() or self.port, wait=4.0)
                    deadline = time.time() + 3.0
                    while time.time() < deadline and (self.usb_kind() != "usj" or not self.native_port()):
                        time.sleep(0.1)
                    self._resolve()
                    ack = self.write_qflipper(self.port, timeout=6.0)
                    if ack is None:
                        raise RpcError("qflipper bridge did not appear after trigger")
                deadline = time.time() + 5.0
                while time.time() < deadline and self.usb_kind() != "flipper":
                    time.sleep(0.1)
                if self.usb_kind() != "flipper":
                    raise RpcError(f"qflipper bridge did not appear (kind={self.usb_kind(self.port)})")
                # wait until the CDC node is actually openable
                open_deadline = time.time() + 5.0
                while time.time() < open_deadline:
                    self._resolve()
                    try:
                        if not self.port:
                            raise OSError("no native USB port")
                        self.ser = serial.Serial(self.port, self.baud, timeout=0.02)
                        break
                    except (OSError, serial.SerialException) as e:
                        last = e
                        self.ser = None
                        time.sleep(0.1)
                if self.ser is None:
                    raise RpcError(f"could not open composite CDC: {last!r}")
                self.ser.dtr = False
                time.sleep(0.05)
                self.ser.rts = True
                self.ser.dtr = True
                t0 = time.time()
                buf = b""
                while time.time() - t0 < timeout:
                    d = self.ser.read(4096)
                    if d:
                        buf += d
                        if b">: " in buf:
                            break
                if b">: " in buf:
                    break
                last = buf
                self.ser.close()
                self.ser = None
                time.sleep(0.5)
            except (OSError, serial.SerialException, RpcError) as e:
                last = e
                if self.ser is not None:
                    try:
                        self.ser.close()
                    except Exception:
                        pass
                    self.ser = None
                time.sleep(0.5)
        else:
            raise RpcError(f"connect failed: {last!r}")
        # handshake
        self.ser.write(b"start_rpc_session\r")
        self.ser.flush()
        t0 = time.time()
        buf = b""
        while time.time() - t0 < timeout:
            d = self.ser.read(4096)
            if d:
                buf += d
                if b"start_rpc_session" in buf:
                    time.sleep(0.05)
                    extra = self.ser.read(4096)
                    if extra:
                        marker = b"start_rpc_session\r\n"
                        idx = buf.find(marker)
                        after = b""
                        if idx >= 0:
                            after = buf[idx + len(marker):] + extra
                        else:
                            after = extra
                        self.rx.extend(after)
                    break
        else:
            raise RpcError(f"no rpc session echo; got {buf[:200]!r}")

    def close(self):
        if self.ser:
            try:
                self.ser.close()
            except Exception:
                pass
            self.ser = None

    def _send(self, cmd_id, tag, payload=b""):
        body = make_main(cmd_id, tag, payload)
        self.ser.write(enc_varint(len(body)) + body)
        self.ser.flush()
        if self.verbose:
            print(f">>> cmd={cmd_id} tag={tag} payload={payload[:60]!r}", file=sys.stderr)

    def _pump(self, timeout):
        """Read available bytes for up to timeout seconds; parse complete frames."""
        deadline = time.time() + timeout
        got = False
        while True:
            if self.ser.in_waiting:
                d = self.ser.read(self.ser.in_waiting)
                if d:
                    self.rx.extend(d)
                    got = True
            # parse frames
            while True:
                if len(self.rx) == 0:
                    break
                try:
                    n, i = dec_varint(bytes(self.rx), 0)
                except (IndexError, ValueError):
                    break
                if len(self.rx) < i + n:
                    break
                body = bytes(self.rx[i:i + n])
                del self.rx[:i + n]
                m = parse_main(body)
                if m["content_tag"] == TAG_GUI_SCREEN_FRAME:
                    data, orient = decode_screen_frame(m["content"])
                    self.frames.append((time.time(), data, orient))
                    if len(self.frames) > 20:
                        self.frames = self.frames[-20:]
                else:
                    if self.verbose:
                        print(f"<<< {m}", file=sys.stderr)
                    self.pending.append(m)
            if got and not self.ser.in_waiting:
                # small grace to batch
                time.sleep(0.005)
                if not self.ser.in_waiting:
                    return
            if time.time() >= deadline:
                return

    def wait_for(self, cmd_id, timeout=3.0, match_tags=None):
        deadline = time.time() + timeout
        while time.time() < deadline:
            for idx, m in enumerate(self.pending):
                if m["cmd_id"] == cmd_id and (match_tags is None or m["content_tag"] in match_tags):
                    return self.pending.pop(idx)
            self._pump(min(0.1, max(0.0, deadline - time.time())))
        raise RpcError(f"timeout waiting for cmd_id={cmd_id}")

    # ---- commands ----
    def request(self, tag, payload=b"", timeout=3.0, match_tags=None):
        cid = self.next_id
        self.next_id += 1
        self._send(cid, tag, payload)
        return self.wait_for(cid, timeout=timeout, match_tags=match_tags)

    def ping(self, data=b"ping"):
        cid = self.next_id; self.next_id += 1
        self._send(cid, TAG_PING_REQ, f_bytes(1, data))
        m = self.wait_for(cid)
        if m["content_tag"] != TAG_PING_RESP:
            raise RpcError(f"unexpected ping response {m}")
        return decode_ping(m["content"])

    def device_info(self, timeout=5.0):
        cid = self.next_id; self.next_id += 1
        self._send(cid, TAG_SYSTEM_DEVICE_INFO_REQ, b"")
        info = {}
        deadline = time.time() + timeout
        while time.time() < deadline:
            # find one
            for idx, m in enumerate(self.pending):
                if m["cmd_id"] == cid and m["content_tag"] == TAG_SYSTEM_DEVICE_INFO_RESP:
                    k, v = decode_device_info(m["content"])
                    info[k] = v
                    last = not m["has_next"]
                    self.pending.pop(idx)
                    if last:
                        return info
                    break
            else:
                self._pump(0.1)
        raise RpcError(f"device_info timeout, got keys={list(info)}")

    def storage_info(self, path="/ext"):
        m = self.request(TAG_STORAGE_INFO_REQ, f_bytes(1, path))
        if m["content_tag"] != TAG_STORAGE_INFO_RESP:
            raise RpcError(f"storage_info error {m}")
        return decode_storage_info(m["content"])

    def storage_list(self, path="/ext", include_md5=False, timeout=5.0):
        cid = self.next_id; self.next_id += 1
        payload = f_bytes(1, path)
        if include_md5:
            payload += f_varint(2, 1)
        self._send(cid, TAG_STORAGE_LIST_REQ, payload)
        files = []
        deadline = time.time() + timeout
        while time.time() < deadline:
            found = False
            for idx, m in enumerate(self.pending):
                if m["cmd_id"] == cid and m["content_tag"] == TAG_STORAGE_LIST_RESP:
                    files.extend(decode_storage_list(m["content"]))
                    last = not m["has_next"]
                    self.pending.pop(idx)
                    found = True
                    if last:
                        return files
                    break
                if m["cmd_id"] == cid and m["content_tag"] == TAG_EMPTY:
                    self.pending.pop(idx)
                    raise RpcError(f"storage_list error status={m['status']} path={path}")
            if not found:
                self._pump(0.1)
        raise RpcError(f"storage_list timeout path={path}")

    def storage_read(self, path, timeout=5.0):
        cid = self.next_id
        self.next_id += 1
        self._send(cid, TAG_STORAGE_READ_REQ, f_bytes(1, path))
        chunks = []
        deadline = time.time() + timeout
        while time.time() < deadline:
            found = False
            for idx, m in enumerate(self.pending):
                if m["cmd_id"] != cid:
                    continue
                if m["content_tag"] == TAG_EMPTY:
                    self.pending.pop(idx)
                    raise RpcError(f"storage_read error status={m['status']} path={path}")
                if m["content_tag"] == TAG_STORAGE_READ_RESP:
                    files = decode_storage_list(m["content"])
                    if files:
                        chunks.append(files[0]["data"])
                    last = not m["has_next"]
                    self.pending.pop(idx)
                    found = True
                    if last:
                        return b"".join(chunks)
                    break
            if not found:
                self._pump(0.1)
        raise RpcError(f"storage_read timeout path={path}")

    def storage_write(self, path, data, timeout=5.0):
        file_msg = f_varint(3, len(data)) + f_bytes(4, data)
        payload = f_bytes(1, path) + f_bytes(2, file_msg)
        m = self.request(11, payload, timeout=timeout)
        if m["content_tag"] != TAG_EMPTY or m["status"] != 0:
            raise RpcError(f"storage_write failed status={m['status']} path={path}")
        return True

    def app_start(self, name, args=""):
        payload = f_bytes(1, name)
        if args:
            payload += f_bytes(2, args)
        m = self.request(TAG_APP_START_REQ, payload, timeout=5.0)
        return m["status"]

    def app_lock_status(self):
        m = self.request(TAG_APP_LOCK_STATUS_REQ, b"")
        for tag, wire, val in pb_fields(m["content"]):
            if tag == 1:
                return bool(val)
        return False

    def send_input(self, key, typ):
        if isinstance(key, str):
            key = KEYS[key.upper()]
        if isinstance(typ, str):
            typ = TYPES[typ.upper()]
        payload = f_varint(1, key) + f_varint(2, typ)
        m = self.request(TAG_GUI_SEND_INPUT_REQ, payload, timeout=2.0)
        if m["status"] != 0:
            raise RpcError(f"send_input error status={m['status']}")
        time.sleep(0.04)

    def tap(self, key, long=False):
        self.send_input(key, "PRESS")
        if long:
            time.sleep(0.35)
            self.send_input(key, "LONG")
            time.sleep(0.1)
            self.send_input(key, "RELEASE")
        else:
            time.sleep(0.03)
            self.send_input(key, "SHORT")
            self.send_input(key, "RELEASE")

    def start_stream(self):
        m = self.request(TAG_GUI_START_STREAM_REQ, b"")
        return m["status"]

    def stop_stream(self):
        m = self.request(TAG_GUI_STOP_STREAM_REQ, b"")
        return m["status"]

    def capture(self, wait=0.8, timeout=4.0):
        """Start screen stream, wait for fresh frame(s), stop, return (data, orientation)."""
        self.frames.clear()
        st = self.start_stream()
        if st != 0:
            raise RpcError(f"start_stream failed status={st}")
        t0 = time.time()
        while time.time() - t0 < timeout:
            self._pump(0.1)
            if self.frames:
                # wait a little longer to settle with the most recent frame
                if time.time() - self.frames[-1][0] >= wait:
                    break
        data, orient = (b"", 0)
        if self.frames:
            _, data, orient = self.frames[-1]
        self.stop_stream()
        # drain any trailing frames
        self._pump(0.05)
        self.frames.clear()
        return data, orient

    def reboot(self, mode=0):
        self._send(self.next_id, TAG_SYSTEM_REBOOT_REQ, f_varint(1, mode))
        self.next_id += 1
        time.sleep(0.5)


# ---- image rendering ----
def frame_to_image(data: bytes, orientation: int = 0, scale: int = 4):
    from PIL import Image
    W, H = 128, 64
    im = Image.new("RGB", (W * scale, H * scale), (8, 8, 8))
    px = im.load()
    if len(data) < W * H // 8:
        raise ValueError(f"frame too short: {len(data)}")
    ink = (255, 180, 0)
    for page in range(H // 8):
        for x in range(W):
            b = data[page * W + x]
            if not b:
                continue
            for bit in range(8):
                if b & (1 << bit):
                    y = page * 8 + bit
                    for dy in range(scale):
                        for dx in range(scale):
                            px[x * scale + dx, y * scale + dy] = ink
    return im


def save_frame_png(data, orientation, path, scale=4):
    im = frame_to_image(data, orientation, scale)
    im.save(path)
    return path


def frame_to_ascii(data, orientation=0):
    # 128x64 -> 2x downsample horizontally? keep 1:1 with half-block? simple #/space
    W, H = 128, 64
    lines = []
    for y in range(0, H, 1):
        line = []
        for x in range(W):
            page = y // 8
            bit = y % 8
            b = data[page * W + x] if page * W + x < len(data) else 0
            line.append("#" if (b >> bit) & 1 else " ")
        lines.append("".join(line))
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="auto", help="serial port or auto (native USB-Serial-JTAG/Flipper CDC)")
    ap.add_argument("--serial", default=None, help="USB JTAG serial/MAC substring when several devices are attached")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("-v", "--verbose", action="store_true")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("ping")
    sub.add_parser("info")
    sub.add_parser("lock")
    p = sub.add_parser("screen"); p.add_argument("--out", default="/tmp/flipper_screen.png"); p.add_argument("--ascii", action="store_true")
    p = sub.add_parser("key"); p.add_argument("key"); p.add_argument("--long", action="store_true")
    p = sub.add_parser("app"); p.add_argument("name"); p.add_argument("args", nargs="?", default="")
    p = sub.add_parser("ls"); p.add_argument("path", nargs="?", default="/ext")
    p = sub.add_parser("cat"); p.add_argument("path")
    p = sub.add_parser("reboot")
    args = ap.parse_args()
    r = Rpc(args.port, args.baud, args.verbose, serial_no=args.serial)
    r.connect()
    try:
        if args.cmd == "ping":
            print("ping ->", r.ping())
        elif args.cmd == "info":
            for k, v in r.device_info().items():
                print(f"{k}={v}")
        elif args.cmd == "lock":
            print("locked:", r.app_lock_status())
        elif args.cmd == "screen":
            data, orient = r.capture()
            if not data:
                print("no frame received")
            else:
                save_frame_png(data, orient, args.out)
                print(f"frame {len(data)}B orient={orient} -> {args.out}")
                if args.ascii:
                    print(frame_to_ascii(data, orient))
        elif args.cmd == "key":
            r.tap(args.key, long=args.long)
            print("ok")
        elif args.cmd == "app":
            print("start", args.name, "-> status", r.app_start(args.name, args.args))
        elif args.cmd == "ls":
            for f in r.storage_list(args.path):
                kind = "DIR" if f["type"] else "FILE"
                print(f"{kind:4} {f['size']:>9} {f['name']}")
        elif args.cmd == "cat":
            print(r.storage_read(args.path).decode("utf-8", "replace"))
        elif args.cmd == "reboot":
            r.reboot()
            print("reboot sent")
    finally:
        r.close()


if __name__ == "__main__":
    main()
