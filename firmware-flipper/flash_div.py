#!/usr/bin/env python3
"""ESP32-DIV V2 backup / restore / full-flash helper for the Flipper firmware port.

ESP32-DIV V2 is an ESP32-S3 with 16 MB flash, no PSRAM, connected through a
CP2102 USB-UART bridge (/dev/ttyUSB0). The factory table only uses 8 MB and
has a 0x330000 app slot, which is too small for the ~3.65 MB Flipper32 image.
Flashing the Flipper firmware therefore requires ONE full rewrite:

    bootloader.bin   @ 0x0
    partition-table  @ 0x8000   (partitions_ota_16mb.csv layout)
    furi_esp32.bin   @ 0x10000  (ota_0)
    erase otadata    @ 0xBF0000 (so ota_0 is selected)

NVS at 0x9000 is NOT erased (same offset in both tables).

Safety rules (same as firmware-div/scripts/div_backup.py + div_flash.py):
  - always take a 16 MiB backup first and verify it;
  - restore only from a 16 MiB image matching its .sha256 sidecar;
  - preflight refuses a non-ESP32-S3, non-16 MB device or an unknown table;
  - flash-full refuses without a verified backup, a valid ESP app image and a
    partition table containing the 16 MB dual-OTA layout.

Hardware commands shell out to esptool; host-side parsing/validation is unit
tested in tests/test_flash_div.py (no hardware needed).
"""
import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

FLASH_SIZE = 0x1000000
PART_OFFSET = 0x8000
PART_SIZE = 0x1000

BOOTLOADER_OFFSET = 0x0
APP_OFFSET = 0x10000
OTA0_OFFSET = 0x10000
OTA0_SIZE = 0x5F0000
OTA1_OFFSET = 0x600000
OTA1_SIZE = 0x5F0000
OTADATA_OFFSET = 0xBF0000
OTADATA_SIZE = 0x2000

# Factory DIV V2 table (measured 2026-12-05, used by firmware-div).
DIV_8MB_TABLE = [
    ("nvs", "data", "nvs", 0x9000, 0x5000),
    ("otadata", "data", "ota", 0xE000, 0x2000),
    ("app0", "app", "ota_0", 0x10000, 0x330000),
    ("app1", "app", "ota_1", 0x340000, 0x330000),
    ("spiffs", "data", "spiffs", 0x670000, 0x180000),
    ("coredump", "data", "coredump", 0x7F0000, 0x10000),
]

# Required rows for the Flipper 16 MB dual-OTA table (partitions_ota_16mb.csv).
FLIPPER_16MB_REQUIRED = [
    ("nvs", "data", "nvs", 0x9000, 0x6000),
    ("phy_init", "data", "phy", 0xF000, 0x1000),
    ("ota_0", "app", "ota_0", OTA0_OFFSET, OTA0_SIZE),
    ("ota_1", "app", "ota_1", OTA1_OFFSET, OTA1_SIZE),
    ("otadata", "data", "ota", OTADATA_OFFSET, OTADATA_SIZE),
]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_table(data: bytes):
    """Parse an ESP partition table binary into (name, type, subtype, off, size)."""
    rows = []
    for off in range(0, len(data) - 31, 32):
        e = data[off:off + 32]
        if e[0:2] != b"\xaa\x50":
            continue
        name = e[12:28].split(b"\0")[0].decode("ascii", "replace")
        typ = {0: "app", 1: "data"}.get(e[2], str(e[2]))
        sub = {
            0x00: "ota", 0x01: "phy", 0x02: "nvs", 0x03: "coredump",
            0x10: "ota_0", 0x11: "ota_1", 0x82: "spiffs",
        }.get(e[3], hex(e[3]))
        p_off, p_size = struct.unpack("<II", e[4:12])
        rows.append((name, typ, sub, p_off, p_size))
    return rows


def check_flipper_table(rows) -> bool:
    by_name = {r[0]: r for r in rows}
    for req in FLIPPER_16MB_REQUIRED:
        if by_name.get(req[0]) != req:
            return False
    return True


def identify_table(rows) -> str | None:
    if rows == DIV_8MB_TABLE:
        return "div-8mb"
    if check_flipper_table(rows):
        return "flipper-16mb-ota"
    return None


def tool_argv():
    """Pick an esptool that actually ships the ESP32-S3 stub flasher.

    The distro /usr/bin/esptool (4.7.0 on this host) is missing
    stub_flasher_32s3.json, so prefer an explicit ESPTOOL override, the
    PlatformIO esptool.py, the IDF Python env's esptool module, then PATH.
    """
    env_tool = os.environ.get("ESPTOOL")
    if env_tool:
        return env_tool.split()
    p = Path.home() / ".platformio/packages/tool-esptoolpy/esptool.py"
    if p.is_file():
        return [sys.executable, str(p)]
    idf_env = os.environ.get("IDF_PYTHON_ENV_PATH", "")
    if idf_env and (Path(idf_env) / "bin/python").is_file():
        return [str(Path(idf_env) / "bin/python"), "-m", "esptool"]
    for name in ("esptool.py", "esptool"):
        found = shutil.which(name)
        if found:
            return [found]
    raise SystemExit("esptool/esptool.py not found (set ESPTOOL or install esptool)")


def run(args, capture=False, dry_run=False):
    cmd = [*tool_argv(), *args]
    print("+", " ".join(cmd), flush=True)
    if dry_run:
        return ""
    if capture:
        return subprocess.run(cmd, check=True, text=True, capture_output=True).stdout
    subprocess.run(cmd, check=True)
    return ""


def detect(port: str, baud: int):
    out = run(["--port", port, "--baud", str(baud), "flash_id"], capture=True)
    print(out)
    if "ESP32-S3" not in out:
        raise SystemExit("not an ESP32-S3; refusing (C3 uses ttyACM0/4MB)")
    if not re.search(r"Detected flash size:\s*16MB", out):
        raise SystemExit("flash size is not 16 MB; refusing")
    return out


def read_table(port: str, baud: int, dry_run=False):
    tmp = Path("/tmp/div-flipper-partitions-preflight.bin")
    run(["--port", port, "--baud", str(baud), "read_flash",
         hex(PART_OFFSET), hex(PART_SIZE), str(tmp)], dry_run=dry_run)
    if dry_run:
        return None
    rows = parse_table(tmp.read_bytes())
    tmp.unlink(missing_ok=True)
    return rows


def preflight(port: str, baud: int, dry_run=False):
    if not dry_run:
        detect(port, baud)
    else:
        # In dry-run we may not have hardware; print the intent.
        print("+ esptool --port", port, "--baud", str(baud), "flash_id")
    rows = read_table(port, baud, dry_run=dry_run) if not dry_run else None
    if dry_run:
        print("DRY-RUN: skipping device detection")
        return None
    print("device partitions:", rows)
    name = identify_table(rows)
    if name is None:
        raise SystemExit("device partition table is neither DIV 8MB nor Flipper 16MB OTA; refusing")
    print(f"OK: device is ESP32-S3 16MB with {name} partition table")
    return rows


def validate_app(path: Path) -> int:
    if not path.is_file():
        raise SystemExit(f"app image not found: {path}")
    size = path.stat().st_size
    if size == 0:
        raise SystemExit("app image is empty")
    if size > OTA0_SIZE:
        raise SystemExit(f"app image {size} B > ota_0 slot {OTA0_SIZE} B")
    with path.open("rb") as f:
        magic = f.read(1)
    if magic != b"\xe9":
        raise SystemExit("app image does not start with ESP image magic 0xE9")
    return size


def validate_bootloader(path: Path) -> int:
    if not path.is_file():
        raise SystemExit(f"bootloader not found: {path}")
    size = path.stat().st_size
    if size == 0 or size > 0x8000:
        raise SystemExit(f"bootloader size {size} B invalid (expect 1..32768)")
    with path.open("rb") as f:
        if f.read(1) != b"\xe9":
            raise SystemExit("bootloader does not start with ESP image magic 0xE9")
    return size


def validate_partition_table(path: Path):
    if not path.is_file():
        raise SystemExit(f"partition table not found: {path}")
    size = path.stat().st_size
    # IDF 5.4 writes 0xC00 (3 KiB) by default; older tables are 0x1000.
    if size not in (0xC00, PART_SIZE):
        raise SystemExit(f"partition table size {size} not in (0xc00, {PART_SIZE})")
    rows = parse_table(path.read_bytes())
    if not check_flipper_table(rows):
        raise SystemExit(
            "partition table does not contain the Flipper 16MB dual-OTA layout "
            "(nvs 0x9000/0x6000, ota_0 0x10000/0x5F0000, ota_1 0x600000/0x5F0000, "
            "otadata 0xBF0000/0x2000)")
    return rows


def verify_backup(path: Path) -> str:
    sidecar = path.with_suffix(path.suffix + ".sha256")
    if not path.is_file():
        raise SystemExit(f"backup not found: {path}")
    if not sidecar.is_file():
        raise SystemExit(f"backup sidecar not found: {sidecar}")
    if path.stat().st_size != FLASH_SIZE:
        raise SystemExit("backup is not 16 MiB")
    expected = sidecar.read_text().split()[0]
    actual = sha256_file(path)
    if actual != expected:
        raise SystemExit(f"backup sha256 mismatch: {actual} != {expected}")
    return actual


def backup(port: str, baud: int, out: Path):
    if out.exists():
        raise SystemExit(f"refusing to overwrite {out}")
    detect(port, baud)
    out.parent.mkdir(parents=True, exist_ok=True)
    run(["--port", port, "--baud", str(baud), "read_flash", "0", hex(FLASH_SIZE), str(out)])
    if out.stat().st_size != FLASH_SIZE:
        raise SystemExit(f"backup size {out.stat().st_size} != {FLASH_SIZE}")
    digest = sha256_file(out)
    (out.with_suffix(out.suffix + ".sha256")).write_text(f"{digest}  {out.name}\n")
    print(f"{digest}  {out.name}")
    run(["--port", port, "--baud", str(baud), "verify_flash", "0", str(out)])
    print("OK: backup + sha256 + verify_flash")


def restore(port: str, baud: int, image: Path, sha: str | None, dry_run: bool = False):
    if not image.is_file() or image.stat().st_size != FLASH_SIZE:
        raise SystemExit("image missing or not 16 MiB")
    expected = sha
    sidecar = image.with_suffix(image.suffix + ".sha256")
    if not expected and sidecar.exists():
        expected = sidecar.read_text().split()[0]
    if not expected:
        raise SystemExit("no --sha and no .sha256 sidecar; refusing")
    actual = sha256_file(image)
    if actual != expected:
        raise SystemExit(f"sha256 mismatch: {actual} != {expected}")
    if not dry_run:
        detect(port, baud)
    cmds = [
        ["--port", port, "--baud", str(baud), "write_flash", "0", str(image)],
        ["--port", port, "--baud", str(baud), "verify_flash", "0", str(image)],
    ]
    for args in cmds:
        run(args, dry_run=dry_run)
    if dry_run:
        print("DRY-RUN: no write performed")
        return
    print("OK: restored + verify_flash")


def flash_commands(port: str, baud: int, bootloader: Path, table: Path, app: Path,
                   ota_data: Path | None = None):
    write_args = [
        "--port", port, "--baud", str(baud), "write_flash",
        hex(BOOTLOADER_OFFSET), str(bootloader),
        hex(PART_OFFSET), str(table),
        hex(APP_OFFSET), str(app),
    ]
    cmds = []
    if ota_data is not None:
        write_args += [hex(OTADATA_OFFSET), str(ota_data)]
        cmds.append(write_args)
    else:
        cmds.append(write_args)
        cmds.append(["--port", port, "--baud", str(baud), "erase_region",
                     hex(OTADATA_OFFSET), hex(OTADATA_SIZE)])
    cmds.append(["--port", port, "--baud", str(baud), "verify_flash",
                 hex(APP_OFFSET), str(app)])
    return cmds


def find_ota_data(table: Path) -> Path | None:
    """Locate ota_data_initial.bin (flat artifacts dir or IDF build tree)."""
    for cand in (
        table.resolve().parent / "ota_data_initial.bin",
        table.resolve().parent.parent / "ota_data_initial.bin",
    ):
        if cand.is_file() and 0 < cand.stat().st_size <= OTADATA_SIZE:
            return cand
    return None


def flash_full(port: str, baud: int, bootloader: Path, table: Path, app: Path,
               backup_path: Path, dry_run: bool, ota_data: Path | None = None):
    app_size = validate_app(app)
    bl_size = validate_bootloader(bootloader)
    validate_partition_table(table)
    if ota_data is None:
        ota_data = find_ota_data(table)
    if ota_data is not None:
        if not ota_data.is_file() or ota_data.stat().st_size > OTADATA_SIZE:
            raise SystemExit(f"invalid ota_data image: {ota_data}")
    digest = verify_backup(backup_path)
    if not dry_run:
        preflight(port, baud)
    print(f"app={app_size:,} B @ {hex(APP_OFFSET)}; bootloader={bl_size:,} B; "
          f"backup sha256={digest}; "
          f"otadata={'write '+str(ota_data) if ota_data else 'erase'}")
    for args in flash_commands(port, baud, bootloader, table, app, ota_data):
        run(args, dry_run=dry_run)
    if dry_run:
        print("DRY-RUN: no write performed")
        return
    print("OK: full flash written, otadata erased, verify_flash OK")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--port", default="/dev/ttyUSB0")
    common.add_argument("--baud", type=int, default=921600)
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("preflight", parents=[common])
    p = sub.add_parser("backup", parents=[common])
    p.add_argument("--out", required=True, type=Path)
    p = sub.add_parser("restore", parents=[common])
    p.add_argument("image", type=Path)
    p.add_argument("--sha")
    p.add_argument("--dry-run", action="store_true")
    p = sub.add_parser("flash-full", parents=[common])
    p.add_argument("--bootloader", required=True, type=Path)
    p.add_argument("--partition-table", required=True, type=Path)
    p.add_argument("--app", required=True, type=Path)
    p.add_argument("--backup", required=True, type=Path,
                   help="16 MiB factory backup with .sha256 sidecar")
    p.add_argument("--ota-data", type=Path, default=None,
                   help="optional ota_data_initial.bin (auto-detected in build tree)")
    p.add_argument("--dry-run", action="store_true")

    args = ap.parse_args()
    if args.cmd == "preflight":
        preflight(args.port, args.baud)
    elif args.cmd == "backup":
        backup(args.port, args.baud, args.out)
    elif args.cmd == "restore":
        restore(args.port, args.baud, args.image, args.sha, args.dry_run)
    elif args.cmd == "flash-full":
        flash_full(args.port, args.baud, args.bootloader, args.partition_table,
                   args.app, args.backup, args.dry_run, args.ota_data)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
