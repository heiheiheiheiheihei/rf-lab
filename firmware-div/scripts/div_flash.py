#!/usr/bin/env python3
"""Flash the DIV app to ota_0 only, gated by preflight + verified 16 MB backup.

Does NOT touch bootloader/partition table/NVS. Refuses if:
  - the device is not ESP32-S3/16 MB/8 MB table;
  - the app image is empty, > app0 slot, or has no ESP image magic;
  - the backup has no .sha256 sidecar or the hash does not match.
Use `--dry-run` to exercise all checks and print the commands without writing.
"""
import argparse
import hashlib
import sys
from pathlib import Path

import div_backup as db

APP_OFFSET = 0x10000
APP_SLOT = 0x330000
OTADATA_OFFSET = 0xE000
OTADATA_SIZE = 0x2000


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def validate_app(path: Path) -> int:
    if not path.is_file():
        raise SystemExit(f"app image not found: {path}")
    size = path.stat().st_size
    if size == 0:
        raise SystemExit("app image is empty")
    if size > APP_SLOT:
        raise SystemExit(f"app image {size} B > slot {APP_SLOT} B")
    with path.open("rb") as f:
        magic = f.read(1)
    if magic != b"\xe9":
        raise SystemExit("app image does not start with ESP image magic 0xE9")
    return size


def autodiscover_backup() -> Path:
    """Newest 16 MiB backup that already has a matching .sha256 sidecar.

    The gate stays: a backup must exist, be 16 MiB and hash-match. Only the
    "remember which file" part is automated, because a wrong path guess used to
    cost a full round trip (backup missing / sidecar missing) before any byte
    was written.
    """
    dirs = [
        Path.home() / "DSH/Dev/rf-lab/div-backups",
        Path.home() / "DSH/Dev/div-backups",
        Path("/tmp"),
        Path.cwd(),
    ]
    best: tuple[float, Path] | None = None
    for d in dirs:
        if not d.is_dir():
            continue
        for cand in d.glob("*.bin"):
            if cand.stat().st_size != db.FLASH_SIZE:
                continue
            if not cand.with_suffix(cand.suffix + ".sha256").is_file():
                continue
            mtime = cand.stat().st_mtime
            if best is None or mtime > best[0]:
                best = (mtime, cand)
    if best is None:
        raise SystemExit(
            "no 16 MiB backup with a .sha256 sidecar found in ~/DSH/Dev/rf-lab/div-backups, "
            "/tmp or .; make one (div_backup.py) or pass --backup")
    return best[1]


def verify_backup(path: Path) -> str:
    sidecar = path.with_suffix(path.suffix + ".sha256")
    if not path.is_file():
        raise SystemExit(f"backup not found: {path}")
    if not sidecar.is_file():
        raise SystemExit(f"backup sidecar not found: {sidecar}")
    expected = sidecar.read_text().split()[0]
    actual = sha256_file(path)
    if actual != expected:
        raise SystemExit(f"backup sha256 mismatch: {actual} != {expected}")
    if path.stat().st_size != db.FLASH_SIZE:
        raise SystemExit("backup is not 16 MiB")
    return actual


def commands(port: str, baud: int, image: Path):
    return [
        ["--port", port, "--baud", str(baud), "write_flash", hex(APP_OFFSET), str(image)],
        ["--port", port, "--baud", str(baud), "erase_region", hex(OTADATA_OFFSET), hex(OTADATA_SIZE)],
        ["--port", port, "--baud", str(baud), "verify_flash", hex(APP_OFFSET), str(image)],
    ]


def flash(port: str, baud: int, image: Path, backup: Path, dry_run: bool):
    db.preflight(port, baud)
    size = validate_app(image)
    digest = verify_backup(backup)
    print(f"app: {size:,} B -> 0x{APP_OFFSET:x}; backup sha256 {digest}")
    for args in commands(port, baud, image):
        print("+", db.tool(), *args)
    if dry_run:
        print("DRY-RUN: no write performed")
        return
    for args in commands(port, baud, image):
        db.run(args)
    print("OK: app flashed, otadata erased, verify_flash OK")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--port", default="/dev/ttyUSB0")
    common.add_argument("--baud", type=int, default=921600)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("flash-app", parents=[common])
    p.add_argument("--bin", required=True, type=Path)
    p.add_argument("--backup", type=Path, default=None,
                   help="16 MiB image with .sha256 sidecar; default: newest found")
    p.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    if args.cmd == "flash-app":
        backup = args.backup or autodiscover_backup()
        if args.backup is None:
            print(f"backup: auto-discovered {backup}")
        flash(args.port, args.baud, args.bin, backup, args.dry_run)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
