// RF-Lab DIV wrapper around the vendored Flipper Zero Sub-GHz protocol
// library. Ported from flipperzero-firmware lib/subghz (GPL-3.0, pinned commit
// in README.md). Static OOK protocols only; rolling-code/dynamic protocols are
// excluded on purpose (RF-Lab does not clone/replay rolling codes).
#include "div_flipper_subghz.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "environment.h"
#include "furi.h"
#include "lib/flipper_format/flipper_format.h"
#include "lib/flipper_format/flipper_format_i.h"
#include "protocols/base.h"
#include "registry.h"
#include "types.h"

extern const SubGhzProtocolRegistry divf_protocol_registry;

#define DIVF_MAX_PROTOCOLS 64

typedef struct {
  const SubGhzProtocol* protocol;
  SubGhzProtocolDecoderBase* decoder;
} DivfSlot;

static DivfSlot s_slots[DIVF_MAX_PROTOCOLS];
static int s_slot_count = -1;
static SubGhzEnvironment* s_env = NULL;
static const SubGhzProtocolRegistry* s_reg = NULL;

static void divf_init(void) {
  if (s_slot_count >= 0) return;
  s_reg = &divf_protocol_registry;
  s_env = subghz_environment_alloc();
  subghz_environment_set_protocol_registry(s_env, s_reg);
  s_slot_count = 0;
  const size_t n = subghz_protocol_registry_count(s_reg);
  for (size_t i = 0; i < n && s_slot_count < DIVF_MAX_PROTOCOLS; ++i) {
    const SubGhzProtocol* p = subghz_protocol_registry_get_by_index(s_reg, i);
    if (!p || !p->decoder || !p->decoder->alloc) continue;
    void* d = p->decoder->alloc(s_env);
    if (!d) continue;
    s_slots[s_slot_count].protocol = p;
    s_slots[s_slot_count].decoder = (SubGhzProtocolDecoderBase*)d;
    ++s_slot_count;
  }
}

int divf_protocol_count(void) {
  divf_init();
  return (int)subghz_protocol_registry_count(s_reg);
}

const char* divf_protocol_name(int idx) {
  divf_init();
  const SubGhzProtocol* p = subghz_protocol_registry_get_by_index(s_reg, (size_t)idx);
  return p ? p->name : NULL;
}

typedef struct {
  int matches;
  bool have;
  uint32_t freq_hz;
  const char* preset_name;
  divf_signal_t best;
} DivfDecodeCtx;

static void divf_decode_cb(SubGhzProtocolDecoderBase* base, void* context) {
  DivfDecodeCtx* ctx = (DivfDecodeCtx*)context;
  if (!ctx || !base) return;
  ctx->matches++;

  divf_signal_t cand;
  memset(&cand, 0, sizeof cand);
  if (base->protocol && base->protocol->name) {
    snprintf(cand.protocol, sizeof cand.protocol, "%s", base->protocol->name);
  }
  cand.freq_hz = ctx->freq_hz;
  snprintf(cand.preset, sizeof cand.preset, "%s",
           ctx->preset_name ? ctx->preset_name : "AM650");

  FuriString* preset = furi_string_alloc_set(cand.preset);
  FlipperFormat* ff = flipper_format_string_alloc();
  SubGhzRadioPreset rp = {
      .name = preset,
      .frequency = ctx->freq_hz,
      .data = NULL,
      .data_size = 0,
  };
  const SubGhzProtocolStatus st =
      subghz_protocol_decoder_base_serialize(base, ff, &rp);
  if (st == SubGhzProtocolStatusOk) {
    FuriString* s = furi_string_alloc();
    if (flipper_format_read_string(ff, "Protocol", s)) {
      snprintf(cand.protocol, sizeof cand.protocol, "%s", furi_string_get_cstr(s));
    }
    uint32_t bit = 0;
    if (flipper_format_read_uint32(ff, "Bit", &bit, 1)) {
      cand.bits = (uint8_t)(bit > 255 ? 255 : bit);
    }
    uint8_t key[8] = {0};
    if (flipper_format_read_hex(ff, "Key", key, sizeof key)) {
      uint64_t v = 0;
      for (size_t i = 0; i < sizeof key; ++i) v = (v << 8) | key[i];
      cand.key = v;
    }
    uint32_t te = 0;
    if (flipper_format_read_uint32(ff, "TE", &te, 1)) cand.te = te;
    uint32_t guard = 0;
    if (flipper_format_read_uint32(ff, "Guard_time", &guard, 1)) cand.guard_time = guard;
    snprintf(cand.sub_text, sizeof cand.sub_text, "%s", divf_flipper_format_get_text(ff));
    furi_string_free(s);
  }
  flipper_format_free(ff);
  furi_string_free(preset);

  // Drop failed serializations / impossible bit counts (a mis-fed decoder can
  // report an uninitialised or >64-bit value; 64 bit is the generic data width).
  if (cand.bits == 0 || cand.bits > 64) return;
  if (!ctx->have || cand.bits > ctx->best.bits) {
    ctx->best = cand;
    ctx->have = true;
  }
}

static void divf_feed(uint8_t level, uint32_t duration) {
  for (int i = 0; i < s_slot_count; ++i) {
    const SubGhzProtocol* p = s_slots[i].protocol;
    const SubGhzProtocolDecoderBase* base = s_slots[i].decoder;
    if (p && p->decoder && p->decoder->feed) {
      p->decoder->feed((void*)base, level != 0, duration);
    }
  }
}

typedef struct {
  const uint16_t* durations;
  const uint8_t* levels;
} DivfArrayDecodeCtx;

static uint16_t divf_arr_dur(size_t i, void* c) {
  return ((DivfArrayDecodeCtx*)c)->durations[i];
}
static uint8_t divf_arr_lvl(size_t i, void* c) { return ((DivfArrayDecodeCtx*)c)->levels[i]; }

bool divf_decode_iter(
    divf_duration_fn durations,
    divf_level_fn levels,
    void* context,
    size_t count,
    uint32_t freq_hz,
    const char* preset_name,
    divf_signal_t* out,
    int* matches) {
  divf_init();
  if (!durations || !levels || !count || !out) return false;
  if (matches) *matches = 0;

  DivfDecodeCtx ctx;
  memset(&ctx, 0, sizeof ctx);
  ctx.freq_hz = freq_hz ? freq_hz : 433920000UL;
  ctx.preset_name = preset_name;
  for (int i = 0; i < s_slot_count; ++i) {
    const SubGhzProtocol* p = s_slots[i].protocol;
    SubGhzProtocolDecoderBase* base = s_slots[i].decoder;
    if (p->decoder->reset) p->decoder->reset((void*)base);
    subghz_protocol_decoder_base_set_decoder_callback(base, divf_decode_cb, &ctx);
  }
  for (size_t i = 0; i < count; ++i) {
    divf_feed(levels(i, context) ? 1 : 0, durations(i, context));
  }
  if (matches) *matches = ctx.matches;
  if (!ctx.have) return false;
  *out = ctx.best;
  return true;
}

bool divf_decode(
    const uint16_t* durations_us,
    const uint8_t* levels,
    size_t count,
    uint32_t freq_hz,
    const char* preset_name,
    divf_signal_t* out,
    int* matches) {
  DivfArrayDecodeCtx c = {durations_us, levels};
  return divf_decode_iter(divf_arr_dur, divf_arr_lvl, &c, count, freq_hz, preset_name,
                          out, matches);
}

bool divf_build_key_sub(const divf_signal_t* sig, char* out, size_t out_n) {
  if (!sig || !out || !out_n) return false;
  if (!sig->sub_text[0]) return false;
  snprintf(out, out_n, "%s", sig->sub_text);
  return out[0] != '\0';
}

// Extract a single-line key from a .sub text (trimmed, NUL-terminated).
static bool sub_find_kv(const char* text, const char* key, char* out, size_t out_n) {
  if (!text || !key || !out || out_n < 2) return false;
  const size_t klen = strlen(key);
  const char* p = text;
  while (*p) {
    const char* line = p;
    const char* nl = strchr(line, '\n');
    size_t llen = nl ? (size_t)(nl - line) : strlen(line);
    if (llen && line[llen - 1] == '\r') --llen;
    size_t off = 0;
    while (off < llen && (line[off] == ' ' || line[off] == '\t')) ++off;
    if (off + klen < llen && memcmp(line + off, key, klen) == 0) {
      size_t i = off + klen;
      while (i < llen && (line[i] == ' ' || line[i] == '\t')) ++i;
      if (i < llen && line[i] == ':') {
        const char* v = line + i + 1;
        const char* vend = line + llen;
        while (v < vend && (*v == ' ' || *v == '\t')) ++v;
        while (vend > v && (vend[-1] == ' ' || vend[-1] == '\t')) --vend;
        const size_t n = (size_t)(vend - v);
        if (n >= out_n) return false;
        memcpy(out, v, n);
        out[n] = '\0';
        return true;
      }
    }
    p = nl ? nl + 1 : line + llen;
  }
  return false;
}

static bool parse_u32_dec(const char* s, uint32_t* out) {
  if (!s || !out) return false;
  char* end = NULL;
  const unsigned long v = strtoul(s, &end, 10);
  if (end == s) return false;
  while (*end == ' ' || *end == '\t') ++end;
  if (*end != '\0') return false;
  *out = (uint32_t)v;
  return true;
}

static bool parse_u64_hex_key(const char* s, uint64_t* out) {
  char buf[128];
  if (!s || !out) return false;
  snprintf(buf, sizeof buf, "%s", s);
  char* save = NULL;
  char* tok = strtok_r(buf, " \t,", &save);
  uint64_t v = 0;
  int count = 0;
  while (tok) {
    char* end = NULL;
    const unsigned long byte = strtoul(tok, &end, 16);
    if (end == tok || *end != '\0' || byte > 0xFF) return false;
    v = (v << 8) | (uint64_t)(byte & 0xFF);
    ++count;
    if (count > 8) return false;
    tok = strtok_r(NULL, " \t,", &save);
  }
  if (count == 0) return false;
  *out = v;
  return true;
}

typedef struct {
  uint16_t* durations;
  uint8_t* levels;
  size_t n;
} DivfArrayEdgeCtx;

static void divf_arr_edge_cb(uint16_t duration, uint8_t level, void* context) {
  DivfArrayEdgeCtx* c = (DivfArrayEdgeCtx*)context;
  c->durations[c->n] = duration;
  c->levels[c->n] = level;
  ++c->n;
}

static bool divf_encode_ff(
    const char* sub_text,
    size_t max_edges,
    divf_edge_cb out,
    void* out_ctx,
    size_t* edge_count,
    char* err,
    size_t err_n) {
  divf_init();
  if (!sub_text || !out || !edge_count) return false;
  *edge_count = 0;
  char proto_name[DIVF_PROTOCOL_NAME_MAX + 1];
  if (!sub_find_kv(sub_text, "Protocol", proto_name, sizeof proto_name)) {
    if (err && err_n) snprintf(err, err_n, "no protocol");
    return false;
  }
  const SubGhzProtocol* p = subghz_protocol_registry_get_by_name(s_reg, proto_name);
  if (!p) {
    if (err && err_n) snprintf(err, err_n, "unknown protocol");
    return false;
  }
  if (!p->encoder || !p->encoder->alloc || !p->encoder->deserialize ||
      !p->encoder->yield) {
    if (err && err_n) snprintf(err, err_n, "protocol not encodable");
    return false;
  }
  FlipperFormat* ff = divf_flipper_format_alloc_from_text(sub_text);
  if (!ff) {
    if (err && err_n) snprintf(err, err_n, "oom");
    return false;
  }
  const uint32_t one = 1;
  flipper_format_update_uint32(ff, "Repeat", &one, 1);
  void* enc = p->encoder->alloc(s_env);
  bool ok = false;
  if (enc) {
    const SubGhzProtocolStatus st = p->encoder->deserialize(enc, ff);
    if (st == SubGhzProtocolStatusOk) {
      size_t n = 0;
      bool finished = false;
      for (;;) {
        const LevelDuration ld = p->encoder->yield(enc);
        if (level_duration_is_reset(ld)) {
          finished = true;
          break;
        }
        if (level_duration_is_wait(ld)) continue;
        const uint32_t d = level_duration_get_duration(ld);
        if (d == 0) continue;
        if (n >= max_edges) break;
        out((uint16_t)(d > 65535u ? 65535u : d), level_duration_get_level(ld) ? 1 : 0,
            out_ctx);
        ++n;
      }
      if (finished && n > 0) {
        *edge_count = n;
        ok = true;
      } else if (err && err_n) {
        snprintf(err, err_n, finished ? "empty upload" : "edge overflow");
      }
    } else if (err && err_n) {
      snprintf(err, err_n, "deserialize failed (%d)", (int)st);
    }
    p->encoder->free(enc);
  } else if (err && err_n) {
    snprintf(err, err_n, "oom");
  }
  flipper_format_free(ff);
  return ok;
}

bool divf_encode_key_cb(
    const char* sub_text,
    size_t max_edges,
    divf_edge_cb out,
    void* context,
    size_t* edge_count,
    char* err,
    size_t err_n) {
  return divf_encode_ff(sub_text, max_edges, out, context, edge_count, err, err_n);
}

bool divf_encode_key(
    const char* sub_text,
    uint16_t* durations_us,
    uint8_t* levels,
    size_t max_edges,
    size_t* edge_count,
    char* err,
    size_t err_n) {
  if (!durations_us || !levels) return false;
  DivfArrayEdgeCtx c = {durations_us, levels, 0};
  return divf_encode_ff(sub_text, max_edges, divf_arr_edge_cb, &c, edge_count, err,
                        err_n);
}

bool divf_load_sub_cb(
    const char* text,
    char* kind_out,
    size_t kind_n,
    divf_signal_t* sig,
    size_t max_edges,
    divf_edge_cb out,
    void* context,
    size_t* edge_count,
    uint32_t* freq_hz,
    char* err,
    size_t err_n) {
  if (err && err_n) err[0] = '\0';
  if (edge_count) *edge_count = 0;
  if (!text || !sig || !out || !edge_count) return false;
  memset(sig, 0, sizeof *sig);
  if (kind_out && kind_n) kind_out[0] = '\0';

  char filetype[64];
  if (!sub_find_kv(text, "Filetype", filetype, sizeof filetype)) {
    if (err && err_n) snprintf(err, err_n, "no filetype");
    return false;
  }
  const bool is_raw = strstr(filetype, "RAW File") != NULL;
  const bool is_key = strstr(filetype, "Key File") != NULL;
  if (!is_raw && !is_key) {
    if (err && err_n) snprintf(err, err_n, "not subghz file");
    return false;
  }

  char freq_s[32] = "";
  uint32_t freq = 433920000UL;
  if (sub_find_kv(text, "Frequency", freq_s, sizeof freq_s) && parse_u32_dec(freq_s, &freq)) {
    // keep parsed value
  } else {
    freq = 433920000UL;
  }
  if (!((freq >= 300000000UL && freq <= 500000000UL) ||
        (freq >= 779000000UL && freq <= 928000000UL))) {
    freq = 433920000UL;
  }
  if (freq_hz) *freq_hz = freq;
  sig->freq_hz = freq;

  char preset[32] = "";
  if (sub_find_kv(text, "Preset", preset, sizeof preset)) {
    snprintf(sig->preset, sizeof sig->preset, "%s", preset);
  } else {
    snprintf(sig->preset, sizeof sig->preset, "FuriHalSubGhzPresetOok650Async");
  }

  if (is_key) {
    if (kind_out && kind_n) snprintf(kind_out, kind_n, "%s", "KEY");
    char proto[sizeof sig->protocol];
    if (!sub_find_kv(text, "Protocol", proto, sizeof proto)) {
      if (err && err_n) snprintf(err, err_n, "no protocol");
      return false;
    }
    snprintf(sig->protocol, sizeof sig->protocol, "%s", proto);
    char tmp[64] = "";
    uint32_t v = 0;
    if (sub_find_kv(text, "Bit", tmp, sizeof tmp) && parse_u32_dec(tmp, &v)) {
      sig->bits = (uint8_t)(v > 255 ? 255 : v);
    }
    if (sub_find_kv(text, "Key", tmp, sizeof tmp)) {
      uint64_t k = 0;
      if (parse_u64_hex_key(tmp, &k)) sig->key = k;
    }
    if (sub_find_kv(text, "TE", tmp, sizeof tmp) && parse_u32_dec(tmp, &v)) sig->te = v;
    if (sub_find_kv(text, "Guard_time", tmp, sizeof tmp) && parse_u32_dec(tmp, &v)) {
      sig->guard_time = v;
    }
    snprintf(sig->sub_text, sizeof sig->sub_text, "%s", text);
    char e[48] = "";
    if (!divf_encode_ff(text, max_edges, out, context, edge_count, e, sizeof e)) {
      if (err && err_n) snprintf(err, err_n, "%s", e);
      return false;
    }
    return true;
  }

  // RAW file: RAW_Data lines carry signed durations (positive = high, 0 = stop).
  if (kind_out && kind_n) snprintf(kind_out, kind_n, "%s", "RAW");
  snprintf(sig->protocol, sizeof sig->protocol, "%s", "RAW");
  size_t n = 0;
  const char* p = text;
  bool stopped = false;
  while (*p && !stopped) {
    const char* line = p;
    const char* nl = strchr(line, '\n');
    size_t llen = nl ? (size_t)(nl - line) : strlen(line);
    if (llen && line[llen - 1] == '\r') --llen;
    const char key[] = "RAW_Data:";
    size_t off = 0;
    while (off < llen && (line[off] == ' ' || line[off] == '\t')) ++off;
    if (off + sizeof(key) - 1 <= llen &&
        memcmp(line + off, key, sizeof(key) - 1) == 0) {
      const char* q = line + off + sizeof(key) - 1;
      const char* end = line + llen;
      while (q < end && !stopped) {
        while (q < end && (*q == ' ' || *q == '\t' || *q == ',')) ++q;
        if (q >= end) break;
        char* e = NULL;
        const long v = strtol(q, &e, 10);
        if (e == q) {
          if (err && err_n) snprintf(err, err_n, "bad raw data");
          return false;
        }
        q = e;
        if (v == 0) {
          stopped = true;
          break;
        }
        const unsigned long mag = v < 0 ? (unsigned long)(-v) : (unsigned long)v;
        if (n >= max_edges) {
          if (err && err_n) snprintf(err, err_n, "too many edges");
          return false;
        }
        out((uint16_t)(mag > 65535UL ? 65535UL : mag), v > 0 ? 1 : 0, context);
        ++n;
      }
    }
    p = nl ? nl + 1 : line + llen;
  }
  if (n == 0) {
    if (err && err_n) snprintf(err, err_n, "no raw data");
    return false;
  }
  *edge_count = n;
  return true;
}

bool divf_load_sub(
    const char* text,
    char* kind_out,
    size_t kind_n,
    divf_signal_t* sig,
    uint16_t* durations_us,
    uint8_t* levels,
    size_t max_edges,
    size_t* edge_count,
    uint32_t* freq_hz,
    char* err,
    size_t err_n) {
  if (!durations_us || !levels) return false;
  DivfArrayEdgeCtx c = {durations_us, levels, 0};
  return divf_load_sub_cb(text, kind_out, kind_n, sig, max_edges, divf_arr_edge_cb, &c,
                          edge_count, freq_hz, err, err_n);
}
