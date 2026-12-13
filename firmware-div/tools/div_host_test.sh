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

echo "== envelope JSON =="
python3 "$ROOT/firmware-div/test/host/check_json.py" "$OUT"

echo "OK: DIV host tests passed"
