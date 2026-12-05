#!/usr/bin/env python3
"""Regenerate the DIV console page asset before a PlatformIO build.

Single source: web/index.html + web/app.css + web/app.js -> tools/build_web.py
--target div --header. Outputs (generated, do not edit by hand):

    firmware-div/src/web/index.html.gz   served by div_http.cpp at "/"
    firmware-div/src/div_web_asset.h     DIV_WEB_GZ[] / DIV_WEB_GZ_LEN / DIV_WEB_UI_HASH

The same built page is used by the C3 firmware; the device picks the console at
boot from /api/hello target="div" (docs/06-div-ui-contract.md §1.2/§3.2).

Wire once in firmware-div/platformio.ini (the lead owns that file):

    extra_scripts =
        pre:scripts/embed_web.py
        pre:scripts/pio_check_partitions.py

It also injects the build fingerprint used by divrt::hello(): DIV_UI (page build
id) and DIV_BUILD (short git SHA, "+" when the web/console sources are dirty).
Both macros already have #ifndef defaults in shared.h ("dev"/"local"), so a
build without this script still compiles.
"""
Import("env")

import pathlib
import re
import subprocess
import sys

project = pathlib.Path(env.subst("$PROJECT_DIR")).resolve()
root = project.parent
script = root / "tools" / "build_web.py"


def git(*args: str) -> str:
    try:
        return subprocess.check_output(
            ["git", *args], cwd=str(root), text=True, stderr=subprocess.DEVNULL
        ).strip()
    except Exception:
        return ""


sha = git("rev-parse", "--short=7", "HEAD") or "nogit"
dirty = git(
    "status", "--porcelain", "--",
    "web/index.html", "web/app.css", "web/app.js",
    "firmware-div/src",
    ":(exclude)firmware-div/src/web/index.html.gz",
    ":(exclude)firmware-div/src/div_web_asset.h",
    "tools/build_web.py",
)
build_id = sha + ("+dirty" if dirty else "")

cmd = [sys.executable, str(script), "--target", "div", "--header"]
if "--check" in sys.argv:
    cmd.append("--check")
else:
    cmd.append("--quiet")
    print(f"[div-web] building embedded console from {script}")
subprocess.check_call(cmd, cwd=str(root))

header = project / "src" / "div_web_asset.h"
m = re.search(r'#define DIV_WEB_UI_HASH "([0-9a-f]{8})"', header.read_text(encoding="utf-8"))
ui_hash = m.group(1) if m else "dev"

# -D... macros must reach the compiler as strings; same escaping as the C3
# firmware/scripts/embed_web.py.
env.Append(BUILD_FLAGS=[
    f'-DDIV_BUILD=\\"{build_id}\\"',
    f'-DDIV_UI=\\"{ui_hash}\\"',
])
print(f"[div-web] ui={ui_hash} build={build_id}")
