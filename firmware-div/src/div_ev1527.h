// Portable EV1527 decode over a captured edge list.
//
// The capture buffer stores durations plus a packed level bitmap with different
// ownership/volatile rules on device and on the host, so this takes accessor
// callables instead of raw pointers. Header-only and Arduino-free so the host
// test can run it against a recorded bench capture.
#pragma once
#include <stdint.h>

namespace divev {

// A frame is sync(H ~380, L ~9.8 ms) followed by 24 (H, L) pairs; a 1 has the
// longer HIGH. Real captures can start or end mid-bit, so the payload may sit
// on either side of the sync.
template <typename DurFn, typename LvlFn>
bool decode(uint16_t n, DurFn dur, LvlFn lvl, uint32_t* code) {
  if (n < 50) return false;
  auto decodeAt = [&](uint16_t start, uint32_t& out) -> bool {
    if (static_cast<uint32_t>(start) + 48 > n) return false;
    uint32_t v = 0;
    for (uint16_t k = 0; k < 24; ++k) {
      const uint16_t a = static_cast<uint16_t>(start + 2 * k);
      const uint16_t b = static_cast<uint16_t>(a + 1);
      if (lvl(a) == lvl(b)) return false;  // levels must alternate
      const uint16_t da = dur(a);
      const uint16_t db = dur(b);
      if (da < 150 || db < 150 || da > 5000 || db > 5000) return false;
      v = (v << 1) | ((da > db) ? 1u : 0u);
    }
    out = v;
    return true;
  };
  for (uint16_t i = 1; i < n; ++i) {
    if (dur(i) < 3000) continue;  // sync gap, either polarity
    uint32_t found = 0;
    if (decodeAt(static_cast<uint16_t>(i + 1), found) ||
        (i + 2 < n && decodeAt(static_cast<uint16_t>(i + 2), found)) ||
        (i >= 49 && decodeAt(static_cast<uint16_t>(i - 49), found)) ||
        (i >= 48 && decodeAt(static_cast<uint16_t>(i - 48), found))) {
      *code = found;
      return true;
    }
  }
  return false;
}

}  // namespace divev
