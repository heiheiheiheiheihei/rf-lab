#!/usr/bin/env bash
# Build the ESP32-DIV Flipper firmware target from the pinned Flipper32 checkout.
#
# Requires ESP-IDF v5.4.1 (the port's WIFITE adapter hard-checks the exact IDF
# version). Usage:
#   ./build_div.sh [flipper32_checkout] [build_dir]
#   IDF_PATH=/path/to/esp-idf-v5.4.1 ./build_div.sh
#   ALLOW_ANY_IDF=1 ./build_div.sh   # compile-check only, not for flashing
#
# Environment:
#   IDF_PATH                 ESP-IDF v5.4.1 checkout (default ~/esp/esp-idf)
#   IDF_PYTHON_ENV_PATH      optional: existing IDF Python env (avoids sourcing export.sh)
#   IDF_PYTHON_CHECK_CONSTRAINTS=0  skip host Python pin check (used with a reused env)
#   PATH                     must contain xtensa-esp-elf-gcc / xtensa-esp32s3-elf-gcc
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
SRC="${1:-$HOME/DSH/Dev/flipper32-div}"
BUILD_DIR="${2:-build_esp32div}"
IDF="${IDF_PATH:-$HOME/esp/esp-idf}"
MAX_APP=0x5F0000

if [ ! -f "$IDF/tools/idf.py" ]; then
    echo "error: ESP-IDF not found at $IDF (set IDF_PATH)" >&2
    exit 2
fi

version="$(git -C "$IDF" describe --tags --always 2>/dev/null || echo unknown)"
case "$version" in
    v5.4.1*|5.4.1*) ;;
    *)
        echo "error: ESP-IDF at $IDF is '$version'; Flipper32 requires v5.4.1" >&2
        if [ "${ALLOW_ANY_IDF:-0}" != "1" ]; then
            echo "       (set ALLOW_ANY_IDF=1 only for a non-flashable compile check)" >&2
            exit 2
        fi
        echo "warning: ALLOW_ANY_IDF=1 set; build output is for compile checks only" >&2
        ;;
esac

# Fetch + overlay/patch are idempotent.
"$HERE/fetch_upstream.sh" "$SRC"
"$HERE/apply.sh" "$SRC"

cd "$SRC"
export IDF_PATH="$IDF"
export IDF_TARGET=esp32s3

if [ -n "${IDF_PYTHON_ENV_PATH:-}" ] && [ -x "$IDF_PYTHON_ENV_PATH/bin/python" ]; then
    PY="$IDF_PYTHON_ENV_PATH/bin/python"
else
    # Standard installed IDF: bring python + tool paths into the environment.
    # shellcheck disable=SC1091
    source "$IDF/export.sh"
    PY=python
fi

if ! command -v xtensa-esp32s3-elf-gcc >/dev/null 2>&1 && \
   ! command -v xtensa-esp-elf-gcc >/dev/null 2>&1; then
    echo "error: xtensa toolchain not in PATH (source \$IDF/export.sh or add it)" >&2
    exit 2
fi

IDF_ARGS=(-B "$BUILD_DIR"
    -DFLIPPER_BOARD=esp32div
    -DSDKCONFIG="$BUILD_DIR/sdkconfig"
    -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32div")

# Only run set-target when the build dir has no sdkconfig for this target:
# idf.py set-target wipes the build directory and forces a full rebuild.
if [ ! -f "$BUILD_DIR/sdkconfig" ] ||    ! grep -q '^CONFIG_IDF_TARGET="esp32s3"' "$BUILD_DIR/sdkconfig"; then
    "$PY" "$IDF/tools/idf.py" "${IDF_ARGS[@]}" set-target esp32s3
fi
"$PY" "$IDF/tools/idf.py" "${IDF_ARGS[@]}" build

APP="$BUILD_DIR/furi_esp32.bin"
BOOT="$BUILD_DIR/bootloader/bootloader.bin"
TABLE="$BUILD_DIR/partition_table/partition-table.bin"
for f in "$APP" "$BOOT" "$TABLE"; do
    if [ ! -f "$f" ]; then
        echo "error: missing build artifact $f" >&2
        exit 1
    fi
done

size="$(stat -c %s "$APP")"
max_dec=$((MAX_APP))
if [ "$size" -gt "$max_dec" ]; then
    echo "error: app $size B exceeds ota_0 slot $max_dec B" >&2
    exit 1
fi
echo "OK: $APP = $size B ($(( size * 100 / max_dec ))% of ota_0 slot)"
sha256sum "$APP" "$BOOT" "$TABLE"
echo "Next: backup the device, then flash with flash_div.py flash-full (see README.md)"
