#!/usr/bin/env bash
# DIV host tests: descriptor gates (Python) + portable core (C++/JSON).
# No device, no radio. Used by .github/workflows/div.yml and locally.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

echo "== registry gates =="
python3 "$ROOT/firmware-div/tools/div_contract_test.py"
python3 "$ROOT/firmware-div/tools/gen_tools_header.py" --check
python3 "$ROOT/firmware-div/tools/gen_ui_tokens.py" --check

echo "== core C++ =="
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -I "$ROOT/firmware-div/src" \
  "$ROOT/firmware-div/test/host/div_core_test.cpp" \
  "$ROOT/firmware-div/src/div_core.cpp" \
  -o "$OUT/div_core_test"
"$OUT/div_core_test" "$OUT"

echo "== EV1527 decoder (bench frame) =="
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -I "$ROOT/firmware-div/src" \
  "$ROOT/firmware-div/test/host/div_ev1527_test.cpp" -o "$OUT/div_ev1527_test"
"$OUT/div_ev1527_test"

echo "== Sub-GHz brute facts =="
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -I "$ROOT/firmware-div/src" \
  "$ROOT/firmware-div/test/host/div_brute_test.cpp" -o "$OUT/div_brute_test"
"$OUT/div_brute_test"

echo "== Flipper Sub-GHz wrapper =="
# Vendored Flipper protocol library is C (GPL-3.0, see lib/flipper_subghz/);
# compile it with gcc so designated initializers / C idioms stay C.
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra \
  -Wno-unused-parameter -Wno-unused-function \
  -I "$ROOT/firmware-div/lib/flipper_subghz" \
  "$ROOT/firmware-div/test/host/div_flipper_test.c" \
  $(find "$ROOT/firmware-div/lib/flipper_subghz" -name '*.c' | sort) \
  -lm -o "$OUT/div_flipper_test"
"$OUT/div_flipper_test"

echo "== envelope JSON =="
python3 "$ROOT/firmware-div/test/host/check_json.py" "$OUT"

echo "OK: DIV host tests passed"
