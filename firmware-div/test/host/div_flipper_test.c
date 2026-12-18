// Host regression for the vendored Flipper Sub-GHz protocol library wrapper:
// .sub Key/RAW parsing, encoder synthesis, decoder round-trip and protocol list.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "div_flipper_subghz.h"

static int g_fail = 0;
#define CHECK(cond, msg)                                  \
  do {                                                    \
    if (!(cond)) {                                        \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
      ++g_fail;                                           \
    }                                                     \
  } while (0)

static const char* kKeySub =
    "Filetype: Flipper SubGhz Key File\n"
    "Version: 1\n"
    "Frequency: 433920000\n"
    "Preset: FuriHalSubGhzPresetOok650Async\n"
    "Protocol: Princeton\n"
    "Bit: 24\n"
    "Key: 00 00 00 00 00 55 55 03\n"
    "TE: 390\n";

static const char* kRawSub =
    "Filetype: Flipper SubGhz RAW File\n"
    "Version: 1\n"
    "Frequency: 315000000\n"
    "Preset: FuriHalSubGhzPresetOok650Async\n"
    "Protocol: RAW\n"
    "RAW_Data: 380 -9800 380 -380 1140 -380\n"
    "RAW_Data: 380 -1140 0\n";

static void add_edge(uint16_t* d, uint8_t* l, size_t* n, uint8_t lvl, uint16_t us) {
  if (*n >= 4096) return;
  d[*n] = us;
  l[*n] = lvl;
  ++*n;
}

static void add_ev1527_frame(uint16_t* d, uint8_t* l, size_t* n, uint32_t code) {
  add_edge(d, l, n, 1, 380);
  add_edge(d, l, n, 0, 9800);
  for (int b = 23; b >= 0; --b) {
    const int one = (code >> b) & 1;
    add_edge(d, l, n, 1, (uint16_t)(one ? 1140 : 380));
    add_edge(d, l, n, 0, (uint16_t)(one ? 380 : 1140));
  }
}

int main(void) {
  CHECK(divf_protocol_count() == 33, "33 static protocols in registry");
  int have_princeton = 0;
  for (int i = 0; i < divf_protocol_count(); ++i) {
    const char* n = divf_protocol_name(i);
    if (n && strcmp(n, "Princeton") == 0) have_princeton = 1;
  }
  CHECK(have_princeton, "Princeton is registered");

  uint16_t dur[4096];
  uint8_t lvl[4096];
  size_t edges = 0;
  divf_signal_t sig;
  uint32_t freq = 0;
  char kind[8] = "";
  char err[64] = "";

  // 1) .sub Key -> one synthesized frame.
  CHECK(divf_load_sub(kKeySub, kind, sizeof kind, &sig, dur, lvl, 4096, &edges,
                      &freq, err, sizeof err),
        "parse Key .sub");
  CHECK(strcmp(kind, "KEY") == 0, "Key kind");
  CHECK(freq == 433920000UL, "Key frequency");
  CHECK(strcmp(sig.protocol, "Princeton") == 0, "Key protocol");
  CHECK(sig.key == 0x555503ULL, "Key value");
  CHECK(sig.bits == 24, "Key bits");
  CHECK(edges > 40 && edges <= 100, "Key synthesized edges");
  const size_t one_frame = edges;

  // 2) Feed three frames (Flipper decoders confirm on repeated frames).
  uint16_t all_d[4096];
  uint8_t all_l[4096];
  size_t all_n = 0;
  for (int rep = 0; rep < 3; ++rep) {
    for (size_t i = 0; i < one_frame && all_n < 4096; ++i) {
      all_d[all_n] = dur[i];
      all_l[all_n] = lvl[i];
      ++all_n;
    }
  }
  divf_signal_t dec;
  memset(&dec, 0, sizeof dec);
  int matches = 0;
  CHECK(divf_decode(all_d, all_l, all_n, 433920000UL, "AM650", &dec, &matches),
        "decode synthesized Princeton frames");
  CHECK(matches >= 1, "at least one decoder callback");
  CHECK(strcmp(dec.protocol, "Princeton") == 0, "decoded protocol is Princeton");
  CHECK(dec.bits == 24, "decoded bit count");
  CHECK(dec.key == 0x555503ULL, "decoded key round-trips");
  CHECK(strstr(dec.sub_text, "Filetype: Flipper SubGhz Key File") != NULL,
        "decoded sub text has filetype");
  CHECK(strstr(dec.sub_text, "Protocol: Princeton") != NULL, "decoded sub text has protocol");

  char out_sub[640];
  CHECK(divf_build_key_sub(&dec, out_sub, sizeof out_sub), "build key sub");
  CHECK(strstr(out_sub, "Key: 00 00 00 00 00 55 55 03") != NULL, "key text round-trips");

  // 3) Re-encode the decoded signal through the Flipper encoder.
  uint16_t rt_d[4096];
  uint8_t rt_l[4096];
  size_t rt_n = 0;
  CHECK(divf_encode_key(out_sub, rt_d, rt_l, 4096, &rt_n, err, sizeof err),
        "encode decoded key");
  CHECK(rt_n == one_frame, "re-encode edge count matches first encode");
  int same = (rt_n == one_frame);
  for (size_t i = 0; same && i < rt_n; ++i) {
    if (rt_d[i] != dur[i] || rt_l[i] != lvl[i]) same = 0;
  }
  CHECK(same, "re-encoded waveform matches");

  // 4) C3-style EV1527 timings (H380 L9800 sync + 24 pairs) decode through the
  //    Flipper Princeton decoder when repeated.
  size_t ev_n = 0;
  for (int rep = 0; rep < 3; ++rep) add_ev1527_frame(all_d, all_l, &ev_n, 0x555503u);
  memset(&dec, 0, sizeof dec);
  matches = 0;
  CHECK(divf_decode(all_d, all_l, ev_n, 315000000UL, "AM650", &dec, &matches),
        "decode EV1527-style timings");
  CHECK(strcmp(dec.protocol, "Princeton") == 0, "EV1527 timing maps to Princeton");
  CHECK(dec.key == 0x555503ULL, "EV1527 key");

  // 5) RAW .sub parsing (signed durations, multiple RAW_Data lines, stop=0).
  size_t raw_n = 0;
  uint32_t raw_freq = 0;
  char raw_kind[8] = "";
  memset(&sig, 0, sizeof sig);
  CHECK(divf_load_sub(kRawSub, raw_kind, sizeof raw_kind, &sig, dur, lvl, 4096, &raw_n,
                      &raw_freq, err, sizeof err),
        "parse RAW .sub");
  CHECK(strcmp(raw_kind, "RAW") == 0, "RAW kind");
  CHECK(raw_freq == 315000000UL, "RAW frequency");
  CHECK(raw_n == 8, "RAW edges (stops at 0)");
  CHECK(dur[0] == 380 && lvl[0] == 1 && dur[1] == 9800 && lvl[1] == 0,
        "RAW first edges");
  CHECK(dur[7] == 1140 && lvl[7] == 0, "RAW last edge");

  // 6) Unknown protocol rejected; RAW missing data rejected.
  const char* bad =
      "Filetype: Flipper SubGhz Key File\nVersion: 1\nFrequency: 433920000\n"
      "Preset: FuriHalSubGhzPresetOok650Async\nProtocol: Nope\nBit: 24\n"
      "Key: 00 00 00 00 00 55 55 03\n";
  CHECK(!divf_load_sub(bad, kind, sizeof kind, &sig, dur, lvl, 4096, &edges, &freq, err,
                       sizeof err),
        "unknown protocol rejected");
  CHECK(err[0] != '\0', "error string set");
  const char* bad_raw =
      "Filetype: Flipper SubGhz RAW File\nVersion: 1\nFrequency: 433920000\n"
      "Preset: FuriHalSubGhzPresetOok650Async\nProtocol: RAW\n";
  CHECK(!divf_load_sub(bad_raw, kind, sizeof kind, &sig, dur, lvl, 4096, &edges, &freq,
                       err, sizeof err),
        "RAW without data rejected");

  if (g_fail) {
    printf("FAILED: %d\n", g_fail);
    return 1;
  }
  printf("OK: Flipper Sub-GHz wrapper (33 protocols, key/raw sub, encode/decode)\n");
  return 0;
}
