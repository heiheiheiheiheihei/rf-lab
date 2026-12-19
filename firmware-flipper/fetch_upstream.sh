#!/usr/bin/env bash
# Fetch the pinned Flipper32 upstream (GPL-3.0) into a build sandbox.
# Usage: ./fetch_upstream.sh [dest]   (default: ~/DSH/Dev/flipper32-div)
set -euo pipefail

PIN="e420310605410aa951ab03d65a410cc7aedb7277"
URL="https://github.com/Bacondude117/Flipper32.git"
DEST="${1:-$HOME/DSH/Dev/flipper32-div}"

if [ -e "$DEST/.git" ]; then
    echo "Existing checkout: $DEST ($(git -C "$DEST" rev-parse --short HEAD))"
    exit 0
fi

mkdir -p "$DEST"
git -C "$DEST" init -q
git -C "$DEST" remote add origin "$URL"
git -C "$DEST" fetch --depth 1 origin "$PIN"
git -C "$DEST" checkout -q FETCH_HEAD
echo "Fetched Flipper32 @ $PIN into $DEST"
