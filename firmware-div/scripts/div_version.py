#!/usr/bin/env python3
"""Inject the DIV build fingerprint for a BLE-only build.

There is no embedded web page any more, so this replaces the old embed_web.py:
DIV_BUILD is the short git SHA ("+" when tracked sources are dirty) and DIV_UI
is the on-device TFT shell id. Both macros have #ifndef defaults in shared.h.
"""
Import("env")

import pathlib
import subprocess

root = pathlib.Path(env.subst("$PROJECT_DIR")).resolve().parent


def git(*args):
    try:
        return subprocess.check_output(
            ["git", *args], cwd=str(root), text=True, stderr=subprocess.DEVNULL
        ).strip()
    except Exception:
        return ""


sha = git("rev-parse", "--short=7", "HEAD") or "nogit"
dirty = git("status", "--porcelain", "--", "firmware-div/src", "firmware-div/scripts")
build_id = sha + ("+dirty" if dirty else "")
env.Append(BUILD_FLAGS=[
    f'-DDIV_BUILD=\\"{build_id}\\"',
    '-DDIV_UI=\\"tft1\\"',
])
print(f"[div-version] build={build_id} ui=tft1")
