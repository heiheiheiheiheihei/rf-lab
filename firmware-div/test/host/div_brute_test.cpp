// Host regression for the shared Sub-GHz brute/de Bruijn facts recovered from
// the vendored ESP32-DIV SubBrute feature.
#include <cstdio>
#include <cstring>
#include <stdint.h>

#include "div_brute.h"

static int g_fail = 0;
#define CHECK(cond, msg)                                      \
  do {                                                        \
    if (!(cond)) {                                            \
      std::fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
      ++g_fail;                                               \
    }                                                         \
  } while (0)

int main() {
  CHECK(divbrute::kFreqCount == 18, "18 upstream frequencies");
  CHECK(divbrute::kBitsChoiceCount == 7, "7 bit widths");
  CHECK(divbrute::kPulseChoiceCount == 4, "4 pulse choices");
  CHECK(divbrute::debruijnTotal(8) == 255, "8-bit debruijn length");
  CHECK(divbrute::debruijnTotal(12) == 4095, "12-bit debruijn length");
  CHECK(divbrute::lfsrMask(8) == 0xFF, "8-bit mask");

  for (int i = 0; i < divbrute::kBitsChoiceCount; ++i) {
    const uint8_t n = divbrute::kBitsChoices[i];
    if (n > 12) continue;  // keep the host test fast
    const uint32_t total = divbrute::debruijnTotal(n);
    uint32_t state = 1;
    uint8_t seen[4096];
    std::memset(seen, 0, sizeof seen);
    for (uint32_t i = 0; i < total; ++i) {
      CHECK(state != 0 && state <= divbrute::lfsrMask(n), "state in range");
      if (state < sizeof seen) {
        CHECK(seen[state] == 0, "LFSR visits each state once");
        seen[state] = 1;
      }
      const uint32_t bit = divbrute::lfsrNext(n, &state);
      (void)bit;
    }
    CHECK(state == 1, "LFSR returns to seed after 2^n-1 steps");
  }

  if (g_fail) {
    std::printf("FAILED: %d\n", g_fail);
    return 1;
  }
  std::printf("OK: div_brute (taps/masks/debruijn periods)\n");
  return 0;
}
