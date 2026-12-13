// Host regression for the captured-waveform EV1527 decoder (no radio needed).
#include <cstdio>
#include <cstdint>
#include "../src/div_ev1527.h"

static int g_fail = 0;

static void expect(bool cond, const char* what) {
  if (!cond) {
    std::printf("FAIL %s\n", what);
    ++g_fail;
  }
}

// Bench capture 2026-12-13 (315 MHz, C3 LONG 21): 50 edges, clean EV1527.
static const uint16_t kBenchDur[] = {
    380, 9800, 380, 1140, 1140, 380, 380, 1140, 1140, 380, 380, 1140, 1140, 380,
    380, 1140, 1140, 380, 380, 1140, 1140, 380, 380, 1140, 1140, 380, 380, 1140,
    1140, 380, 380, 1140, 1140, 380, 380, 1140, 380, 1140, 380, 1140, 380, 1140,
    380, 1140, 380, 1140, 1140, 380, 380, 1140};
static constexpr uint16_t kBenchN = sizeof(kBenchDur) / sizeof(kBenchDur[0]);

static uint32_t decodeBench() {
  auto dur = [](uint16_t i) { return kBenchDur[i]; };
  auto lvl = [](uint16_t i) { return static_cast<uint8_t>(i % 2 == 0 ? 1 : 0); };
  uint32_t code = 0;
  if (!divev::decode(kBenchN, dur, lvl, &code)) return 0xFFFFFFFFu;
  return code;
}

// Textbook frame for a code, as the replay path synthesises it.
static void synth(uint32_t code, uint16_t* dur, uint8_t* lvl, uint16_t* n) {
  uint16_t k = 0;
  auto put = [&](uint8_t l, uint16_t d) { dur[k] = d; lvl[k] = l; ++k; };
  put(1, 380);
  put(0, 9800);
  for (int b = 23; b >= 0; --b) {
    const bool one = ((code >> b) & 1u) != 0;
    put(1, one ? 1140 : 380);
    put(0, one ? 380 : 1140);
  }
  *n = k;
}

int main() {
  const uint32_t bench = decodeBench();
  std::printf("bench capture  -> 0x%06X\n", bench);
  // The module transmits 23 payload bits + a mandatory 1 end bit, so the raw
  // EV1527 decode of this bench frame is one LSB low; the service normalises it
  // back with |= 1 (the module's receiver only accepts frames ending in 1).
  expect(bench == 0x555502u, "raw bench decode is 0x555502 (module clears LSB on air)");

  uint16_t dur[64];
  uint8_t lvl[64];
  uint16_t n = 0;
  synth(0x555503u, dur, lvl, &n);
  uint32_t code = 0;
  auto d = [&](uint16_t i) { return dur[i]; };
  auto l = [&](uint16_t i) { return lvl[i]; };
  expect(divev::decode(n, d, l, &code) && code == 0x555503u,
         "synth round-trip 0x555503");

  // Truncated (mid-frame, no sync) must not decode.
  uint16_t shortDur[20] = {380, 1140, 1140, 380, 380, 1140, 1140, 380};
  uint8_t shortLvl[20] = {1, 0, 1, 0, 1, 0, 1, 0};
  auto sd = [&](uint16_t i) { return shortDur[i]; };
  auto sl = [&](uint16_t i) { return shortLvl[i]; };
  uint32_t junk = 0;
  expect(!divev::decode(8, sd, sl, &junk), "short buffer rejected");

  if (g_fail) {
    std::printf("%d failure(s)\n", g_fail);
    return 1;
  }
  std::printf("OK: EV1527 decoder (bench frame + synth round-trip)\n");
  return 0;
}
