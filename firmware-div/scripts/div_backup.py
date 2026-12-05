#!/usr/bin/env python3
"""DIV V2 16 MB backup / verify / restore / preflight.

Safety rules:
  - backup first, verify, then any flash;
  - restore only from a 16 MiB image whose sha256 matches its .sha256 file or --sha;
  - preflight refuses a non-ESP32-S3 or non-16 MB device (e.g. the C3 on ttyACM0).

Hardware commands shell out to `esptool.py`; host-only parsing is unit-tested.
"""
import argparse
import hashlib
import re
import shutil
import subprocess
import sys
from pathlib import Path

FLASH_SIZE = 0x1000000
PART_OFFSET = 0x8000
PART_SIZE = 0x1000
EXPECTED = [
    ("nvs", "data", "nvs", 0x9000, 0x5000),
    ("otadata", "data", "ota", 0xE000, 0x2000),
    ("app0", "app", "ota_0", 0x10000, 0x330000),
    ("app1", "app", "ota_1", 0x340000, 0x330000),
    ("spiffs", "data", "spiffs", 0x670000, 0x180000),
    ("coredump", "data", "coredump", 0x7F0000, 0x10000),
]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_table(data: bytes):
    rows = []
    for off in range(0, len(data) - 31, 32):
        e = data[off:off + 32]
        if e[0:2] != b"\xaa\x50":
            continue
        name = e[12:28].split(b"\0")[0].decode("ascii", "replace")
        typ = {0: "app", 1: "data"}.get(e[2], str(e[2]))
        sub = e[3]
        sub_name = {0x00: "ota", 0x01: "phy", 0x02: "nvs", 0x10: "ota_0",
                    0x11: "ota_1", 0x82: "spiffs", 0x03: "coredump"}.get(sub, hex(sub))
        import struct
        p_off, p_size = struct.unpack("<II", e[4:12])
        rows.append((name, typ, sub_name, p_off, p_size))
    return rows


def tool() -> str:
    for name in ("esptool.py", "esptool"):
        p = shutil.which(name)
        if p:
            return p
    raise SystemExit("esptool.py not found (activate the PlatformIO penv)")


def run(args, capture=False):
    cmd = [tool(), *args]
    print("+", " ".join(cmd), flush=True)
    if capture:
        return subprocess.run(cmd, check=True, text=True, capture_output=True).stdout
    subprocess.run(cmd, check=True)
    return ""


def detect(port: str, baud: int) -> str:
    out = run(["--port", port, "--baud", str(baud), "flash_id"], capture=True)
    print(out)
    if "ESP32-S3" not in out:
        raise SystemExit("not an ESP32-S3; refusing (C3 uses ttyACM0/4MB)")
    if not re.search(r"Detected flash size:\s*16MB", out):
        raise SystemExit("flash size is not 16 MB; refusing")
    return out


def preflight(port: str, baud: int):
    detect(port, baud)
    tmp = Path("/tmp/div-partitions-preflight.bin")
    run(["--port", port, "--baud", str(baud), "read_flash",
         hex(PART_OFFSET), hex(PART_SIZE), str(tmp)])
    rows = parse_table(tmp.read_bytes())
    tmp.unlink(missing_ok=True)
    print("device partitions:", rows)
    if rows != EXPECTED:
        raise SystemExit("device partition table != measured 8 MB table; refusing")
    print("OK: device is ESP32-S3 16MB with the measured 8MB partition table")


def backup(port: str, baud: int, out: Path):
    if out.exists():
        raise SystemExit(f"refusing to overwrite {out}")
    detect(port, baud)
    run(["--port", port, "--baud", str(baud), "read_flash", "0", hex(FLASH_SIZE), str(out)])
    if out.stat().st_size != FLASH_SIZE:
        raise SystemExit(f"backup size {out.stat().st_size} != {FLASH_SIZE}")
    digest = sha256_file(out)
    (out.with_suffix(out.suffix + ".sha256")).write_text(f"{digest}  {out.name}\n")
    print(out.with_suffix(out.suffix + ".sha256").read_text().strip())
    run(["--port", port, "--baud", str(baud), "verify_flash", "0", str(out)])
    print("OK: backup + sha256 + verify_flash")


def verify(port: str, baud: int, image: Path):
    if image.stat().st_size != FLASH_SIZE:
        raise SystemExit("image is not 16 MiB")
    digest = sha256_file(image)
    print(f"sha256 {digest}")
    run(["--port", port, "--baud", str(baud), "verify_flash", "0", str(image)])
    print("OK: verify_flash")


def restore(port: str, baud: int, image: Path, sha: str | None, dry_run: bool = False):
    if image.stat().st_size != FLASH_SIZE:
        raise SystemExit("image is not 16 MiB")
    expected = sha
    sidecar = image.with_suffix(image.suffix + ".sha256")
    if not expected and sidecar.exists():
        expected = sidecar.read_text().split()[0]
    if not expected:
        raise SystemExit("no --sha and no .sha256 sidecar; refusing")
    actual = sha256_file(image)
    if actual != expected:
        raise SystemExit(f"sha256 mismatch: {actual} != {expected}")
    detect(port, baud)
    cmds = [
        ["--port", port, "--baud", str(baud), "write_flash", "0", str(image)],
        ["--port", port, "--baud", str(baud), "verify_flash", "0", str(image)],
    ]
    for args in cmds:
        print("+", tool(), *args)
    if dry_run:
        print("DRY-RUN: no write performed")
        return
    for args in cmds:
        run(args)
    print("OK: restored + verify_flash")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--port", default="/dev/ttyUSB0")
    common.add_argument("--baud", type=int, default=921600)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("preflight", parents=[common])
    p = sub.add_parser("backup", parents=[common])
    p.add_argument("--out", required=True, type=Path)
    p = sub.add_parser("verify", parents=[common])
    p.add_argument("image", type=Path)
    p = sub.add_parser("restore", parents=[common])
    p.add_argument("image", type=Path)
    p.add_argument("--sha")
    p.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    if args.cmd == "preflight":
        preflight(args.port, args.baud)
    elif args.cmd == "backup":
        backup(args.port, args.baud, args.out)
    elif args.cmd == "verify":
        verify(args.port, args.baud, args.image)
    elif args.cmd == "restore":
        restore(args.port, args.baud, args.image, args.sha, args.dry_run)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
