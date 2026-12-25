#!/usr/bin/env bash
# Apply the ESP32-DIV V2 board overlay + patch onto a pinned Flipper32 checkout.
# Usage: ./apply.sh [flipper32_checkout]
#   default: ~/DSH/Dev/flipper32-div
# Set ALLOW_ANY_COMMIT=1 to apply on top of a different upstream commit.
set -euo pipefail

PIN="e420310605410aa951ab03d65a410cc7aedb7277"
HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
DEST="${1:-$HOME/DSH/Dev/flipper32-div}"

if [ ! -d "$DEST/.git" ]; then
    echo "error: $DEST is not a git checkout; run ./fetch_upstream.sh first" >&2
    exit 2
fi

HEAD="$(git -C "$DEST" rev-parse HEAD)"
if [ "$HEAD" != "$PIN" ] && [ "${ALLOW_ANY_COMMIT:-0}" != "1" ]; then
    echo "error: $DEST is at $HEAD, expected pinned $PIN" >&2
    echo "       (set ALLOW_ANY_COMMIT=1 to override)" >&2
    exit 2
fi

# 1) New files (overlay) -- copy only if missing or changed.
cp -a "$HERE/overlay/." "$DEST/"

# 2) Patch upstream files, idempotently, in filename order.
shopt -s nullglob
for PATCH in "$HERE"/patches/*.patch; do
    if git -C "$DEST" apply --reverse --check "$PATCH" >/dev/null 2>&1; then
        echo "patch already applied: $(basename "$PATCH")"
    else
        git -C "$DEST" apply --check "$PATCH"
        git -C "$DEST" apply "$PATCH"
        echo "applied $(basename "$PATCH")"
    fi
done

echo "Overlay ready in $DEST (board: esp32div)"
echo "Next: build with ESP-IDF v5.4.1:"
echo "  cd $DEST && ./build.sh --board esp32div --build-only"
