#!/usr/bin/env python3
"""Build the single-file RF-Lab Web UI.

Sources:
  web/index.html   page shell with /*__CSS__*/ and /*__JS__*/ placeholders
  web/app.css      tactical skin
  web/app.js       HTTP/SSE + BLE transport
  web/art/*.svg    hardware plates (also copied to site/assets/)

Outputs (default target, C3/APK/site):
  web/dist/index.html                  human-readable build (debug / screenshot)
  firmware/src/web/index.html.gz       embedded into the firmware (gzip, mtime=0)
  android/app/src/main/assets/index.html  bundled into the APK (same bytes)
  site/assets/terminal.html            live iframe demo for the official site
  site/assets/hw-*.svg                 copies of web/art hardware plates

Outputs (--target div):
  firmware-div/src/web/index.html.gz   DIV console page (same bytes, mtime=0)
  firmware-div/src/div_web_asset.h     C array for div_http.cpp (--header)
The DIV page is the SAME built page as the C3 page (single source: web/); the
device picks the console at boot from /api/hello target="div". No second HTML.

The site demo is the same built page plus one preceding script:
site/assets/terminal-demo.js replaces fetch/EventSource with an in-page mock.
It never ships in the firmware.

Run automatically by firmware/scripts/embed_web.py (C3) and
firmware-div/scripts/embed_web.py (DIV) before a PlatformIO build.
`--check` verifies the generated artifacts match the sources without writing.
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
HTML = ROOT / "web" / "index.html"
CSS = ROOT / "web" / "app.css"
JS = ROOT / "web" / "app.js"
DIST = ROOT / "web" / "dist" / "index.html"
FW_GZ = ROOT / "firmware" / "src" / "web" / "index.html.gz"
DIV_FW_GZ = ROOT / "firmware-div" / "src" / "web" / "index.html.gz"
DIV_HEADER = ROOT / "firmware-div" / "src" / "div_web_asset.h"
ANDROID = ROOT / "android" / "app" / "src" / "main" / "assets" / "index.html"
SITE_DEMO = ROOT / "site" / "assets" / "terminal.html"
SITE_DEMO_SCRIPT = '<script src="terminal-demo.js"></script>\n'
ART = ROOT / "web" / "art"
SITE_ASSETS = ROOT / "site" / "assets"
HW_ART = ("hw-assembly.svg", "hw-assembly-m.svg", "hw-core.svg", "hw-rf.svg")
HW_PLACEHOLDER = "<!--__HW_ASSEMBLY__-->"
HW_PLACEHOLDER_M = "<!--__HW_ASSEMBLY_M__-->"
UI_HASH_TOKEN = "__UI_HASH__"

# Only these absolute URLs are allowed in the generated page. They are XML
# namespaces (data: favicon), not network requests.
ALLOWED_URL_PREFIXES = ("http://www.w3.org/", "data:image/svg+xml")


def build_html() -> bytes:
    html = HTML.read_text(encoding="utf-8")
    css = CSS.read_text(encoding="utf-8")
    js = JS.read_text(encoding="utf-8")

    if "/*__CSS__*/" not in html or "/*__JS__*/" not in html:
        raise SystemExit("web/index.html is missing /*__CSS__*/ or /*__JS__*/")
    if "</script" in js.lower():
        # An inline script must not terminate early. Escaping the slash is
        # valid JS inside strings and regexes; our source has no such literal.
        js = re.sub(r"</script", r"<\\/script", js, flags=re.IGNORECASE)

    html = html.replace("/*__CSS__*/", css)
    html = html.replace("/*__JS__*/", js)

    external = []
    for match in re.finditer(r"(?:href|src|url)\s*=\s*[\"']([^\"']+)", html):
        url = match.group(1)
        if url.startswith(("http://", "https://")) and not url.startswith(ALLOWED_URL_PREFIXES):
            external.append(url)
    if external:
        raise SystemExit("external resource(s) not allowed: " + ", ".join(sorted(set(external))))

    if HW_PLACEHOLDER not in html or HW_PLACEHOLDER_M not in html:
        raise SystemExit("web/index.html is missing hardware placeholders")
    for placeholder, name in ((HW_PLACEHOLDER, "hw-assembly.svg"),
                              (HW_PLACEHOLDER_M, "hw-assembly-m.svg")):
        art = (ART / name).read_text(encoding="utf-8")
        art = re.sub(r"^<\?xml[^>]*>\s*", "", art)
        if "<script" in art.lower():
            raise SystemExit(f"hardware plate {name} must not contain script")
        html = html.replace(placeholder, art)

    # Content fingerprint: the page tells the user which build it is, on both
    # the device and the APK. Hash the page with the placeholder still in
    # place, then substitute — so the digest does not depend on itself.
    if UI_HASH_TOKEN not in html:
        raise SystemExit("web/index.html is missing __UI_HASH__")
    ui_hash = hashlib.sha256(html.encode("utf-8")).hexdigest()[:8]
    html = html.replace(UI_HASH_TOKEN, ui_hash)

    return html.encode("utf-8")


def build_demo(html: bytes) -> bytes:
    """Official-site iframe: real page + local transport shim, no new UI code."""
    page = html.decode("utf-8")
    if "terminal-demo.js" in page:
        return page.encode("utf-8")
    page = page.replace("<head>", '<head>\n<meta name="robots" content="noindex">', 1)
    at = page.rfind("<script>")
    if at < 0:
        raise SystemExit("web/dist page has no inline app script")
    page = page[:at] + SITE_DEMO_SCRIPT + page[at:]
    return page.encode("utf-8")


def gz(data: bytes) -> bytes:
    # mtime=0 keeps the embedded asset reproducible.
    return gzip.compress(data, compresslevel=9, mtime=0)


def build_asset_header(packed: bytes, ui_hash: str) -> bytes:
    """C array for firmware-div/src/div_http.cpp (served with Content-Encoding).

    Deterministic: same gzip bytes -> same header. DIV_WEB_UI_HASH is the page
    build id (the <meta name="rflab-ui"> value) so the DIV build script can pass
    it to div_rt::hello() as DIV_UI.
    """
    lines = [
        "// Generated by tools/build_web.py --target div --header — do not edit.",
        "// Single source: web/index.html + web/app.css + web/app.js (same page as C3).",
        "#pragma once",
        "#include <stddef.h>",
        "",
        f'#define DIV_WEB_UI_HASH "{ui_hash}"',
        "",
        "static const unsigned char DIV_WEB_GZ[] = {",
    ]
    for i in range(0, len(packed), 16):
        chunk = packed[i:i + 16]
        lines.append("  " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    lines += [
        "};",
        "static const size_t DIV_WEB_GZ_LEN = sizeof(DIV_WEB_GZ);",
        "",
    ]
    return ("\n".join(lines) + "\n").encode("utf-8")


def write_or_check(path: pathlib.Path, data: bytes, check: bool) -> bool:
    if check:
        if not path.exists():
            print(f"MISSING {path.relative_to(ROOT)}")
            return False
        if path.read_bytes() != data:
            print(f"STALE   {path.relative_to(ROOT)}")
            return False
        return True
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return True


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="verify generated files only")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--target", choices=("c3", "div"), default="c3",
                    help="output set: c3 (default: dist/firmware/APK/site) or div")
    ap.add_argument("--header", action="store_true",
                    help="with --target div: also write firmware-div/src/div_web_asset.h")
    args = ap.parse_args()
    if args.header and args.target != "div":
        ap.error("--header requires --target div")

    html = build_html()
    packed = gz(html)
    page = html.decode("utf-8")
    found = re.search(r'name="rflab-ui" content="([0-9a-f]+)"', page)
    ui_hash = found.group(1) if found else "--"

    if args.target == "div":
        ok = True
        ok &= write_or_check(DIV_FW_GZ, packed, args.check)
        # Generate the header when asked; in --check mode also verify it once it
        # exists, so a stale C array cannot silently ship in a firmware build.
        want_header = args.header or (args.check and DIV_HEADER.exists())
        if want_header:
            ok &= write_or_check(DIV_HEADER, build_asset_header(packed, ui_hash), args.check)
        if not args.quiet:
            print(f"target  div  (same page as c3: web/index.html + app.css + app.js)")
            print(f"html    {len(html):7d} B  sha256 {hashlib.sha256(html).hexdigest()[:16]}")
            print(f"ui      {ui_hash}  (DIV_WEB_UI_HASH / hello.ui)")
            print(f"gzip    {len(packed):7d} B  sha256 {hashlib.sha256(packed).hexdigest()[:16]}")
            print(f"page    {DIV_FW_GZ.relative_to(ROOT)}")
            if want_header:
                print(f"header  {DIV_HEADER.relative_to(ROOT)}  DIV_WEB_GZ[{len(packed)}]")
        if args.check and not ok:
            return 1
        return 0

    demo = build_demo(html)

    ok = True
    ok &= write_or_check(DIST, html, args.check)
    ok &= write_or_check(FW_GZ, packed, args.check)
    ok &= write_or_check(SITE_DEMO, demo, args.check)
    for name in HW_ART:
        ok &= write_or_check(SITE_ASSETS / name, (ART / name).read_bytes(), args.check)
    # Android may not be checked out; only verify if the file already exists.
    if ANDROID.exists() or not args.check:
        ok &= write_or_check(ANDROID, html, args.check)

    if not args.quiet:
        print(f"html   {len(html):7d} B  sha256 {hashlib.sha256(html).hexdigest()[:16]}")
        print(f"ui     {ui_hash}  (page build id, shown in HELP)")
        print(f"gzip   {len(packed):7d} B  sha256 {hashlib.sha256(packed).hexdigest()[:16]}")
        print(f"ratio  {100.0 * len(packed) / len(html):5.1f}%")
        print(f"demo   {len(demo):7d} B  {SITE_DEMO.relative_to(ROOT)}")
        print(f"art    4 SVGs -> site/assets/ (wiring wide/portrait, core, rf)")
    if args.check and not ok:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
