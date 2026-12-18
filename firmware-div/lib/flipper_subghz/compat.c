// Compatibility layer implementation for the vendored Flipper Sub-GHz
// protocol library: FuriString, in-memory FlipperFileFormat, Stream and the
// reduced SubGhzEnvironment. Host-compilable.
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "furi.h"
#include "environment.h"
#include "lib/flipper_format/flipper_format.h"
#include "lib/flipper_format/flipper_format_i.h"
#include "lib/toolbox/stream/stream.h"

struct FuriString {
  char* p;
  size_t len;
  size_t cap;
};

static void fs_reserve(FuriString* s, size_t need) {
  if (need + 1 <= s->cap) return;
  size_t cap = s->cap ? s->cap : 64;
  while (cap < need + 1) cap *= 2;
  char* np = (char*)realloc(s->p, cap);
  assert(np);
  s->p = np;
  s->cap = cap;
}

FuriString* furi_string_alloc(void) {
  FuriString* s = (FuriString*)calloc(1, sizeof(FuriString));
  assert(s);
  fs_reserve(s, 0);
  s->p[0] = '\0';
  return s;
}

FuriString* furi_string_alloc_set(const char* value) {
  FuriString* s = furi_string_alloc();
  furi_string_set(s, value ? value : "");
  return s;
}

void furi_string_free(FuriString* s) {
  if (!s) return;
  free(s->p);
  free(s);
}

static void fs_set_n(FuriString* s, const char* value, size_t length) {
  if (!s) return;
  if (!value) length = 0;
  fs_reserve(s, length);
  if (length) memcpy(s->p, value, length);
  s->p[length] = '\0';
  s->len = length;
}

// Flipper signature: substring of another FuriString starting at offset.
void furi_string_set_n(FuriString* s, const FuriString* source, size_t offset, size_t length) {
  if (!s) return;
  if (!source) {
    fs_set_n(s, "", 0);
    return;
  }
  const char* value = furi_string_get_cstr(source);
  const size_t len = strlen(value);
  if (offset > len) offset = len;
  if (length > len - offset) length = len - offset;
  fs_set_n(s, value + offset, length);
}

void furi_string_set(FuriString* s, const char* value) {
  fs_set_n(s, value ? value : "", value ? strlen(value) : 0);
}

void furi_string_cat(FuriString* s, const char* value) {
  if (!s || !value) return;
  const size_t n = strlen(value);
  if (!n) return;
  fs_reserve(s, s->len + n);
  memcpy(s->p + s->len, value, n);
  s->len += n;
  s->p[s->len] = '\0';
}

static void fs_cat_n(FuriString* s, const char* value, size_t n) {
  if (!s || !value || !n) return;
  fs_reserve(s, s->len + n);
  memcpy(s->p + s->len, value, n);
  s->len += n;
  s->p[s->len] = '\0';
}

void furi_string_cat_printf(FuriString* s, const char* format, ...) {
  if (!s || !format) return;
  va_list ap;
  va_start(ap, format);
  va_list ap2;
  va_copy(ap2, ap);
  const int n = vsnprintf(NULL, 0, format, ap);
  va_end(ap);
  if (n > 0) {
    fs_reserve(s, s->len + (size_t)n);
    vsnprintf(s->p + s->len, (size_t)n + 1, format, ap2);
    s->len += (size_t)n;
  }
  va_end(ap2);
}

void furi_string_printf(FuriString* s, const char* format, ...) {
  if (!s) return;
  furi_string_clear(s);
  if (!format) return;
  va_list ap;
  va_start(ap, format);
  va_list ap2;
  va_copy(ap2, ap);
  const int n = vsnprintf(NULL, 0, format, ap);
  va_end(ap);
  if (n > 0) {
    fs_reserve(s, (size_t)n);
    vsnprintf(s->p, (size_t)n + 1, format, ap2);
    s->len = (size_t)n;
  }
  va_end(ap2);
}

const char* furi_string_get_cstr(const FuriString* s) { return s && s->p ? s->p : ""; }

size_t furi_string_size(const FuriString* s) { return s ? s->len : 0; }

void furi_string_clear(FuriString* s) {
  if (!s) return;
  s->len = 0;
  if (s->p) s->p[0] = '\0';
}

void furi_delay_ms(uint32_t milliseconds) { (void)milliseconds; }

void divf_compat_crash(void) {
  fprintf(stderr, "[flipper_subghz] assert/crash path reached\n");
  abort();
}

// ── Stream ──────────────────────────────────────────────────────────────────
void stream_clean(Stream* stream) {
  if (stream && stream->data) furi_string_clear(stream->data);
}

// ── FlipperFormat ───────────────────────────────────────────────────────────
struct FlipperFormat {
  FuriString* text;
  Stream stream;
  char* path;
};

FlipperFormat* flipper_format_string_alloc(void) {
  FlipperFormat* ff = (FlipperFormat*)calloc(1, sizeof(FlipperFormat));
  assert(ff);
  ff->text = furi_string_alloc();
  ff->stream.data = ff->text;
  return ff;
}

FlipperFormat* flipper_format_file_alloc(Storage* storage) {
  (void)storage;
  return flipper_format_string_alloc();
}

void flipper_format_free(FlipperFormat* ff) {
  if (!ff) return;
  free(ff->path);
  furi_string_free(ff->text);
  free(ff);
}

Stream* flipper_format_get_raw_stream(FlipperFormat* ff) { return ff ? &ff->stream : NULL; }

static bool ff_find(const FlipperFormat* ff, const char* key, const char** val, size_t* val_len) {
  if (!ff || !key) return false;
  const char* p = furi_string_get_cstr(ff->text);
  const size_t klen = strlen(key);
  while (*p) {
    const char* line = p;
    const char* nl = strchr(line, '\n');
    size_t llen = nl ? (size_t)(nl - line) : strlen(line);
    const char* next = nl ? nl + 1 : line + llen;
    if (llen && line[llen - 1] == '\r') --llen;
    size_t off = 0;
    while (off < llen && (line[off] == ' ' || line[off] == '\t')) ++off;
    if (off < llen && line[off] != '#') {
      const char* colon = (const char*)memchr(line + off, ':', llen - off);
      if (colon) {
        size_t kend = (size_t)(colon - (line + off));
        while (kend > 0 && (line[off + kend - 1] == ' ' || line[off + kend - 1] == '\t')) --kend;
        if (kend == klen && memcmp(line + off, key, klen) == 0) {
          const char* v = colon + 1;
          const char* vend = line + llen;
          while (v < vend && (*v == ' ' || *v == '\t')) ++v;
          while (vend > v && (vend[-1] == ' ' || vend[-1] == '\t')) --vend;
          if (val) *val = v;
          if (val_len) *val_len = (size_t)(vend - v);
          return true;
        }
      }
    }
    p = next;
  }
  return false;
}

static void ff_append_line(FlipperFormat* ff, const char* key, const char* val, size_t val_len) {
  furi_string_cat(ff->text, key);
  furi_string_cat(ff->text, ": ");
  fs_cat_n(ff->text, val, val_len);
  furi_string_cat(ff->text, "\n");
}

bool flipper_format_file_open_existing(FlipperFormat* ff, const char* path) {
  if (!ff || !path) return false;
  FILE* f = fopen(path, "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  const long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz < 0 || sz > 65536) {
    fclose(f);
    return false;
  }
  char* buf = (char*)malloc((size_t)sz + 1);
  if (!buf) {
    fclose(f);
    return false;
  }
  const size_t got = fread(buf, 1, (size_t)sz, f);
  fclose(f);
  buf[got] = '\0';
  fs_set_n(ff->text, buf, got);
  free(buf);
  return true;
}

bool flipper_format_file_open_always(FlipperFormat* ff, const char* path) {
  if (!ff || !path) return false;
  furi_string_clear(ff->text);
  free(ff->path);
  ff->path = (char*)malloc(strlen(path) + 1);
  if (!ff->path) return false;
  strcpy(ff->path, path);
  return true;
}

bool flipper_format_file_open_append(FlipperFormat* ff, const char* path) {
  return flipper_format_file_open_existing(ff, path) ||
         flipper_format_file_open_always(ff, path);
}

bool flipper_format_file_close(FlipperFormat* ff) {
  if (!ff || !ff->path) return false;
  FILE* f = fopen(ff->path, "wb");
  if (!f) return false;
  const size_t n = furi_string_size(ff->text);
  const size_t w = n ? fwrite(furi_string_get_cstr(ff->text), 1, n, f) : 0;
  fclose(f);
  return w == n;
}

bool flipper_format_write_header_cstr(
    FlipperFormat* ff,
    const char* type,
    const uint32_t version) {
  if (!ff || !type) return false;
  ff_append_line(ff, "Filetype", type, strlen(type));
  char buf[16];
  const int n = snprintf(buf, sizeof buf, "%lu", (unsigned long)version);
  ff_append_line(ff, "Version", buf, (size_t)(n > 0 ? n : 0));
  return true;
}

bool flipper_format_write_comment_cstr(FlipperFormat* ff, const char* comment) {
  if (!ff) return false;
  furi_string_cat(ff->text, "# ");
  furi_string_cat(ff->text, comment ? comment : "");
  furi_string_cat(ff->text, "\n");
  return true;
}

bool flipper_format_write_string_cstr(FlipperFormat* ff, const char* key, const char* value) {
  if (!ff || !key) return false;
  const char* v = value ? value : "";
  ff_append_line(ff, key, v, strlen(v));
  return true;
}

bool flipper_format_write_uint32(
    FlipperFormat* ff,
    const char* key,
    const uint32_t* data,
    size_t data_size) {
  if (!ff || !key || (!data && data_size)) return false;
  furi_string_cat(ff->text, key);
  furi_string_cat(ff->text, ":");
  for (size_t i = 0; i < data_size; ++i) {
    char buf[24];
    const int n = snprintf(buf, sizeof buf, " %lu", (unsigned long)data[i]);
    fs_cat_n(ff->text, buf, (size_t)n);
  }
  furi_string_cat(ff->text, "\n");
  return true;
}

bool flipper_format_write_int32(
    FlipperFormat* ff,
    const char* key,
    const int32_t* data,
    size_t data_size) {
  if (!ff || !key || (!data && data_size)) return false;
  furi_string_cat(ff->text, key);
  furi_string_cat(ff->text, ":");
  for (size_t i = 0; i < data_size; ++i) {
    char buf[24];
    const int n = snprintf(buf, sizeof buf, " %ld", (long)data[i]);
    fs_cat_n(ff->text, buf, (size_t)n);
  }
  furi_string_cat(ff->text, "\n");
  return true;
}

static void ff_hex_value(const uint8_t* data, size_t data_size, char* out, size_t out_n) {
  size_t pos = 0;
  for (size_t i = 0; i < data_size && pos + 4 < out_n; ++i) {
    const int n = snprintf(out + pos, out_n - pos, i ? " %02X" : "%02X", data[i]);
    if (n < 0) break;
    pos += (size_t)n;
  }
  if (out_n) out[pos < out_n ? pos : out_n - 1] = '\0';
}

bool flipper_format_write_hex(
    FlipperFormat* ff,
    const char* key,
    const uint8_t* data,
    size_t data_size) {
  if (!ff || !key || (!data && data_size)) return false;
  char buf[768];
  ff_hex_value(data, data_size, buf, sizeof buf);
  ff_append_line(ff, key, buf, strlen(buf));
  return true;
}

bool flipper_format_update_hex(
    FlipperFormat* ff,
    const char* key,
    const uint8_t* data,
    size_t data_size) {
  if (!ff || !key || (!data && data_size)) return false;
  char val[768];
  ff_hex_value(data, data_size, val, sizeof val);
  FuriString* out = furi_string_alloc();
  const char* p = furi_string_get_cstr(ff->text);
  bool replaced = false;
  const size_t klen = strlen(key);
  while (*p) {
    const char* line = p;
    const char* nl = strchr(line, '\n');
    const size_t llen = nl ? (size_t)(nl - line) : strlen(line);
    const char* next = nl ? nl + 1 : line + llen;
    bool match = false;
    if (llen > klen && memcmp(line, key, klen) == 0) {
      size_t i = klen;
      while (i < llen && (line[i] == ' ' || line[i] == '\t')) ++i;
      if (i < llen && line[i] == ':') match = true;
    }
    if (match) {
      furi_string_cat(out, key);
      furi_string_cat(out, ": ");
      furi_string_cat(out, val);
      furi_string_cat(out, "\n");
      replaced = true;
    } else {
      fs_cat_n(out, line, llen);
      furi_string_cat(out, "\n");
    }
    p = next;
  }
  if (!replaced) {
    furi_string_cat(out, key);
    furi_string_cat(out, ": ");
    furi_string_cat(out, val);
    furi_string_cat(out, "\n");
  }
  furi_string_set(ff->text, furi_string_get_cstr(out));
  furi_string_free(out);
  return true;
}

bool flipper_format_read_header(FlipperFormat* ff, FuriString* type, uint32_t* version) {
  const char* v = NULL;
  size_t n = 0;
  if (!ff_find(ff, "Filetype", &v, &n)) return false;
  if (type) fs_set_n(type, v, n);
  if (version) {
    if (!ff_find(ff, "Version", &v, &n)) return false;
    char tmp[32];
    if (n >= sizeof tmp) return false;
    memcpy(tmp, v, n);
    tmp[n] = '\0';
    *version = (uint32_t)strtoul(tmp, NULL, 10);
  }
  return true;
}

bool flipper_format_read_string(FlipperFormat* ff, const char* key, FuriString* data) {
  const char* v = NULL;
  size_t n = 0;
  if (!ff_find(ff, key, &v, &n) || !data) return false;
  fs_set_n(data, v, n);
  return true;
}

static bool ff_copy_value(const FlipperFormat* ff, const char* key, char* out, size_t out_n) {
  const char* v = NULL;
  size_t n = 0;
  if (!ff_find(ff, key, &v, &n) || n >= out_n) return false;
  memcpy(out, v, n);
  out[n] = '\0';
  return true;
}

bool flipper_format_read_uint32(
    FlipperFormat* ff,
    const char* key,
    uint32_t* data,
    size_t data_size) {
  if (!ff || !key || (!data && data_size)) return false;
  char tmp[256];
  if (!ff_copy_value(ff, key, tmp, sizeof tmp)) return false;
  char* save = NULL;
  char* tok = strtok_r(tmp, " \t,", &save);
  size_t i = 0;
  while (tok && i < data_size) {
    char* end = NULL;
    const unsigned long v = strtoul(tok, &end, 10);
    if (end == tok || *end != '\0') return false;
    data[i++] = (uint32_t)v;
    tok = strtok_r(NULL, " \t,", &save);
  }
  return i == data_size;
}

bool flipper_format_read_int32(
    FlipperFormat* ff,
    const char* key,
    int32_t* data,
    size_t data_size) {
  if (!ff || !key || (!data && data_size)) return false;
  char tmp[256];
  if (!ff_copy_value(ff, key, tmp, sizeof tmp)) return false;
  char* save = NULL;
  char* tok = strtok_r(tmp, " \t,", &save);
  size_t i = 0;
  while (tok && i < data_size) {
    char* end = NULL;
    const long v = strtol(tok, &end, 10);
    if (end == tok || *end != '\0') return false;
    data[i++] = (int32_t)v;
    tok = strtok_r(NULL, " \t,", &save);
  }
  return i == data_size;
}

bool flipper_format_read_hex(
    FlipperFormat* ff,
    const char* key,
    uint8_t* data,
    size_t data_size) {
  if (!ff || !key || (!data && data_size)) return false;
  char tmp[768];
  if (!ff_copy_value(ff, key, tmp, sizeof tmp)) return false;
  char* save = NULL;
  char* tok = strtok_r(tmp, " \t,", &save);
  size_t i = 0;
  while (tok && i < data_size) {
    char* end = NULL;
    const unsigned long v = strtoul(tok, &end, 16);
    if (end == tok || *end != '\0' || v > 0xFF) return false;
    data[i++] = (uint8_t)v;
    tok = strtok_r(NULL, " \t,", &save);
  }
  return i == data_size;
}

bool flipper_format_rewind(FlipperFormat* ff) { return ff != NULL; }

bool flipper_format_update_uint32(
    FlipperFormat* ff,
    const char* key,
    const uint32_t* data,
    size_t data_size) {
  if (!ff || !key || (!data && data_size)) return false;
  char val[128];
  size_t pos = 0;
  for (size_t i = 0; i < data_size && pos + 16 < sizeof val; ++i) {
    const int n = snprintf(val + pos, sizeof val - pos, i ? " %lu" : "%lu",
                           (unsigned long)data[i]);
    if (n < 0) break;
    pos += (size_t)n;
  }
  val[pos < sizeof val ? pos : sizeof val - 1] = '\0';
  FuriString* out = furi_string_alloc();
  const char* p = furi_string_get_cstr(ff->text);
  bool replaced = false;
  const size_t klen = strlen(key);
  while (*p) {
    const char* line = p;
    const char* nl = strchr(line, '\n');
    const size_t llen = nl ? (size_t)(nl - line) : strlen(line);
    const char* next = nl ? nl + 1 : line + llen;
    bool match = false;
    if (llen > klen && memcmp(line, key, klen) == 0) {
      size_t i = klen;
      while (i < llen && (line[i] == ' ' || line[i] == '\t')) ++i;
      if (i < llen && line[i] == ':') match = true;
    }
    if (match) {
      furi_string_cat(out, key);
      furi_string_cat(out, ": ");
      furi_string_cat(out, val);
      furi_string_cat(out, "\n");
      replaced = true;
    } else {
      fs_cat_n(out, line, llen);
      if (nl) furi_string_cat(out, "\n");
    }
    p = next;
  }
  if (!replaced) {
    furi_string_cat(out, key);
    furi_string_cat(out, ": ");
    furi_string_cat(out, val);
    furi_string_cat(out, "\n");
  }
  furi_string_set(ff->text, furi_string_get_cstr(out));
  furi_string_free(out);
  return true;
}

FlipperFormat* divf_flipper_format_alloc_from_text(const char* text) {
  FlipperFormat* ff = flipper_format_string_alloc();
  if (ff) furi_string_set(ff->text, text ? text : "");
  return ff;
}

const char* divf_flipper_format_get_text(FlipperFormat* ff) {
  return ff ? furi_string_get_cstr(ff->text) : NULL;
}

// ── Environment ─────────────────────────────────────────────────────────────
struct SubGhzEnvironment {
  const SubGhzProtocolRegistry* registry;
};

SubGhzEnvironment* subghz_environment_alloc(void) {
  return (SubGhzEnvironment*)calloc(1, sizeof(SubGhzEnvironment));
}

void subghz_environment_free(SubGhzEnvironment* instance) { free(instance); }

const SubGhzProtocolRegistry*
    subghz_environment_get_protocol_registry(SubGhzEnvironment* instance) {
  return instance ? instance->registry : NULL;
}

void subghz_environment_set_protocol_registry(
    SubGhzEnvironment* instance,
    const SubGhzProtocolRegistry* protocol_registry) {
  if (instance) instance->registry = protocol_registry;
}

const char* subghz_environment_get_protocol_name_registry(
    SubGhzEnvironment* instance,
    size_t idx) {
  if (!instance || !instance->registry) return NULL;
  const SubGhzProtocol* p =
      subghz_protocol_registry_get_by_index(instance->registry, idx);
  return p ? p->name : NULL;
}
