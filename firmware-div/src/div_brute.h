// Shared Sub-GHz brute/de Bruijn facts, extracted from the vendored upstream
// ESP32-DIV SubBrute feature (firmware-div/src/subghz.cpp, MIT). Both the legacy
// TFT feature and the new subghz.brute service use this single copy.
#pragma once
#include <stdint.h>

namespace divbrute {

// Upstream kBruteFreqList (Hz), used by the auto-sweep/manual frequency options.
static const uint32_t kFreqsHz[] = {
    300000000, 303875000, 304250000, 310000000, 314000000,
    315000000, 318000000, 390000000, 418000000, 433075000,
    433420000, 433920000, 434420000, 434775000, 438900000,
    868350000, 915000000, 925000000,
};
static constexpr int kFreqCount = sizeof(kFreqsHz) / sizeof(kFreqsHz[0]);

static const uint8_t kBitsChoices[] = {8, 10, 12, 16, 18, 20, 24};
static constexpr int kBitsChoiceCount = sizeof(kBitsChoices) / sizeof(kBitsChoices[0]);

static const uint16_t kPulseChoicesUs[] = {250, 350, 400, 500};
static constexpr int kPulseChoiceCount = sizeof(kPulseChoicesUs) / sizeof(kPulseChoicesUs[0]);

// Fibonacci LFSR feedback: taps are 1-indexed from the LSB (upstream taps).
static inline uint32_t lfsrFeedback(uint8_t n, uint32_t state) {
  uint32_t fb = 0;
  switch (n) {
    case 8:
      fb ^= (state >> (8 - 1)) & 1u;
      fb ^= (state >> (6 - 1)) & 1u;
      fb ^= (state >> (5 - 1)) & 1u;
      fb ^= (state >> (4 - 1)) & 1u;
      break;
    case 10:
      fb ^= (state >> (10 - 1)) & 1u;
      fb ^= (state >> (7 - 1)) & 1u;
      break;
    case 12:
      fb ^= (state >> (12 - 1)) & 1u;
      fb ^= (state >> (11 - 1)) & 1u;
      fb ^= (state >> (8 - 1)) & 1u;
      fb ^= (state >> (6 - 1)) & 1u;
      break;
    case 16:
      fb ^= (state >> (16 - 1)) & 1u;
      fb ^= (state >> (14 - 1)) & 1u;
      fb ^= (state >> (13 - 1)) & 1u;
      fb ^= (state >> (11 - 1)) & 1u;
      break;
    case 18:
      fb ^= (state >> (18 - 1)) & 1u;
      fb ^= (state >> (11 - 1)) & 1u;
      break;
    case 20:
      fb ^= (state >> (20 - 1)) & 1u;
      fb ^= (state >> (17 - 1)) & 1u;
      break;
    case 24:
      fb ^= (state >> (24 - 1)) & 1u;
      fb ^= (state >> (23 - 1)) & 1u;
      fb ^= (state >> (22 - 1)) & 1u;
      fb ^= (state >> (17 - 1)) & 1u;
      break;
    default:
      fb = (state >> (n - 1)) & 1u;
      break;
  }
  (void)n;
  return fb & 1u;
}

static inline uint32_t lfsrMask(uint8_t n) {
  return (n >= 32) ? 0xFFFFFFFFu : ((1UL << n) - 1UL);
}

static inline uint32_t debruijnTotal(uint8_t n) {
  return (n >= 32) ? 0xFFFFFFFFu : ((1UL << n) - 1UL);
}

// Advance the LFSR by one bit and return the bit that was emitted.
static inline uint32_t lfsrNext(uint8_t n, uint32_t* state) {
  const uint32_t bit = *state & 1u;
  const uint32_t fb = lfsrFeedback(n, *state);
  *state = ((*state << 1) | fb) & lfsrMask(n);
  return bit;
}

}  // namespace divbrute
