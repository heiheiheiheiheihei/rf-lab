#!/usr/bin/env bash
# Fetch the OFL-licensed Fusion Pixel BDF and the u8g2 bdfconv sources needed to
# regenerate overlay/components/gui/zh_font.c. Only required when the translated
# character set changes; a normal firmware build uses the committed zh_font.c.
# Usage: ./fetch_zh_font_tools.sh [dest]   (default: <repo>/.sandbox/zh-tools)
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "$HERE/.." && pwd)"
DEST="${1:-$ROOT/../.sandbox/zh-tools}"
MOMENTUM_PIN="28b4580a850a6aadea44ce2e5286e0214af75d08"
U8G2_PIN="761f68c0858aa370b4361d81ab8c4c452e76582e"
BDF_SHA256="ebc55ea020ac14be1ee0c37f83bd0d1f6892d64190a7b62a7299faf9c533e3d8"
BDF_SRC="https://raw.githubusercontent.com/kalicyh/Momentum-Firmware-CN/${MOMENTUM_PIN}/tools/u8g2_cn_tools/bdf/fusion-pixel-10px-proportional-zh_hans.bdf"
U8G2_SRC="https://raw.githubusercontent.com/olikraus/u8g2/${U8G2_PIN}/tools/font/bdfconv"

mkdir -p "$DEST/bdfconv-src"
BDF="$DEST/fusion-pixel-10px-proportional-zh_hans.bdf"
if [ ! -f "$BDF" ]; then
    curl -fsSL --retry 3 -o "$BDF" "$BDF_SRC"
fi
echo "${BDF_SHA256}  ${BDF}" | sha256sum -c -

if [ ! -x "$DEST/bdfconv" ]; then
    for f in bdf_8x8.c bdf_font.c bdf_font.h bdf_glyph.c bdf_glyph.h bdf_kern.c \
             bdf_map.c bdf_parser.c bdf_rle.c bdf_tga.c fd.c fd.h main.c; do
        [ -f "$DEST/bdfconv-src/$f" ] || curl -fsSL --retry 3 -o "$DEST/bdfconv-src/$f" "${U8G2_SRC}/${f}"
    done
    gcc -O2 -o "$DEST/bdfconv" "$DEST/bdfconv-src"/*.c
fi
echo "font tools ready: $DEST"
echo "regenerate: python3 tools/zh_l10n_gen.py --font --bdf $BDF --bdfconv $DEST/bdfconv"
