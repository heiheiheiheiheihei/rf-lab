#include "div_ota.h"

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace divota {
namespace {

const esp_partition_t* s_part = nullptr;
esp_ota_handle_t s_handle = 0;
bool s_active = false;
bool s_shaInit = false;
uint32_t s_total = 0;
uint32_t s_written = 0;
uint8_t s_want[32];
mbedtls_sha256_context s_sha;

int8_t b64val(char c) {
  if (c >= 'A' && c <= 'Z') return static_cast<int8_t>(c - 'A');
  if (c >= 'a' && c <= 'z') return static_cast<int8_t>(c - 'a' + 26);
  if (c >= '0' && c <= '9') return static_cast<int8_t>(c - '0' + 52);
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

void sessionEnd(bool ok) {
  if (s_shaInit) {
    mbedtls_sha256_free(&s_sha);
    s_shaInit = false;
  }
  s_part = nullptr;
  s_handle = 0;
  s_active = false;
  (void)ok;
}

void fail(const char* msg) { Serial.printf("[ota] err %s\n", msg); }

}  // namespace

bool active() { return s_active; }

bool handle(const char* line) {
  if (strcmp(line, "OTA") != 0 && strncmp(line, "OTA ", 4) != 0) return false;
  const char* p = line + 3;
  while (*p == ' ') ++p;
  if (*p == '\0') {
    fail("usage");
    return true;
  }

  if (strncmp(p, "STATUS", 6) == 0) {
    Serial.printf("[ota] state=%s written=%lu total=%lu\n", s_active ? "writing" : "idle",
                  static_cast<unsigned long>(s_written), static_cast<unsigned long>(s_total));
    return true;
  }

  if (strncmp(p, "ABORT", 5) == 0) {
    if (s_active && s_part) esp_ota_abort(s_handle);
    sessionEnd(false);
    Serial.println("[ota] aborted");
    return true;
  }

  if (strncmp(p, "BEGIN", 5) == 0) {
    if (s_active) {
      fail("busy");
      return true;
    }
    unsigned long size = 0;
    char shaHex[80] = "";
    if (sscanf(p + 5, "%lu %72s", &size, shaHex) != 2 || strlen(shaHex) != 64 || size == 0) {
      fail("usage: OTA BEGIN <size> <sha256hex>");
      return true;
    }
    for (int i = 0; i < 32; ++i) {
      const int hi = hexv(shaHex[i * 2]);
      const int lo = hexv(shaHex[i * 2 + 1]);
      if (hi < 0 || lo < 0) {
        fail("bad sha");
        return true;
      }
      s_want[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
    if (!part) {
      fail("no ota slot");
      return true;
    }
    if (size > part->size) {
      fail("image too large");
      return true;
    }
    esp_ota_handle_t h = 0;
    const esp_err_t e = esp_ota_begin(part, size, &h);
    if (e != ESP_OK) {
      Serial.printf("[ota] err begin %d\n", static_cast<int>(e));
      return true;
    }
    s_part = part;
    s_handle = h;
    s_total = static_cast<uint32_t>(size);
    s_written = 0;
    s_active = true;
    s_shaInit = true;
    mbedtls_sha256_init(&s_sha);
    mbedtls_sha256_starts_ret(&s_sha, 0);
    Serial.printf("[ota] ready size=%lu slot=%s\n", static_cast<unsigned long>(size), part->label);
    return true;
  }

  if (strncmp(p, "D ", 2) == 0) {
    if (!s_active || !s_part) {
      fail("not armed");
      return true;
    }
    uint8_t out[600];
    size_t outN = 0;
    unsigned acc = 0;
    int bits = 0;
    for (const char* q = p + 2; *q && *q != ' ' && *q != '\r' && *q != '\n'; ++q) {
      if (*q == '=') break;
      const int8_t v = b64val(*q);
      if (v < 0) continue;
      acc = (acc << 6) | static_cast<unsigned>(v);
      bits += 6;
      if (bits >= 8) {
        bits -= 8;
        if (outN < sizeof out) out[outN++] = static_cast<uint8_t>((acc >> bits) & 0xFF);
      }
    }
    if (outN == 0) {
      fail("empty chunk");
      return true;
    }
    if (s_written + outN > s_total) {
      esp_ota_abort(s_handle);
      sessionEnd(false);
      fail("overflow");
      return true;
    }
    const esp_err_t e = esp_ota_write(s_handle, out, outN);
    if (e != ESP_OK) {
      esp_ota_abort(s_handle);
      sessionEnd(false);
      Serial.printf("[ota] err write %d\n", static_cast<int>(e));
      return true;
    }
    mbedtls_sha256_update_ret(&s_sha, out, outN);
    s_written += static_cast<uint32_t>(outN);
    Serial.printf("[ota] ok %lu\n", static_cast<unsigned long>(s_written));
    return true;
  }

  if (strncmp(p, "END", 3) == 0) {
    if (!s_active || !s_part) {
      fail("not armed");
      return true;
    }
    if (s_written != s_total) {
      esp_ota_abort(s_handle);
      sessionEnd(false);
      Serial.printf("[ota] err size %lu/%lu\n", static_cast<unsigned long>(s_written),
                    static_cast<unsigned long>(s_total));
      return true;
    }
    uint8_t got[32] = {0};
    mbedtls_sha256_finish_ret(&s_sha, got);
    bool match = true;
    for (int i = 0; i < 32; ++i) {
      if (got[i] != s_want[i]) match = false;
    }
    const esp_err_t eEnd = esp_ota_end(s_handle);
    s_handle = 0;
    if (!match || eEnd != ESP_OK) {
      esp_ota_abort(s_handle);
      sessionEnd(false);
      Serial.printf("[ota] verify FAIL sha=%s end=%d\n", match ? "ok" : "bad",
                    static_cast<int>(eEnd));
      return true;
    }
    const esp_err_t eBoot = esp_ota_set_boot_partition(s_part);
    if (eBoot != ESP_OK) {
      sessionEnd(false);
      Serial.printf("[ota] err boot %d\n", static_cast<int>(eBoot));
      return true;
    }
    const char* label = s_part->label;
    Serial.printf("[ota] verify ok slot=%s\n", label);
    Serial.flush();
    sessionEnd(true);
    delay(120);
    ESP.restart();
    return true;
  }

  fail("unknown");
  return true;
}

}  // namespace divota
