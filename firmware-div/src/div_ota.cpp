#include "div_ota.h"

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_flash_partitions.h>
#include <esp_rom_crc.h>
#include <esp_partition.h>
#include <esp_spi_flash.h>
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

// The app-side direct flash read (esp_flash_read / esp_partition_read) returns
// 0xFF on this board/firmware while the cache-mapped path (esp_partition_mmap)
// reads the real bytes. esp_ota_end() and esp_ota_set_boot_partition() both
// re-verify the image through the broken direct-read path, so the OTA slot is
// verified here through mmap and the OTA-data entry is written directly.
bool mmapShaMatches(const esp_partition_t* part, uint32_t size, const uint8_t want[32]) {
  const void* ptr = nullptr;
  spi_flash_mmap_handle_t h = 0;
  if (esp_partition_mmap(part, 0, size, SPI_FLASH_MMAP_DATA, &ptr, &h) != ESP_OK || !ptr)
    return false;
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts_ret(&ctx, 0);
  mbedtls_sha256_update_ret(&ctx, static_cast<const uint8_t*>(ptr), size);
  uint8_t got[32] = {0};
  mbedtls_sha256_finish_ret(&ctx, got);
  mbedtls_sha256_free(&ctx);
  spi_flash_munmap(h);
  return memcmp(got, want, 32) == 0;
}

constexpr uint32_t kOtaSecSize = 0x1000;  // R1: otadata is 0x2000, two 4 K sectors

bool otaEntryValid(const esp_ota_select_entry_t* e) {
  if (e->ota_seq == 0xFFFFFFFFu) return false;
  if (e->ota_state == 3u || e->ota_state == 4u) return false;  // INVALID / ABORTED
  return e->crc == esp_rom_crc32_le(0xFFFFFFFFu, reinterpret_cast<const uint8_t*>(&e->ota_seq), 4);
}

int otaActiveIndex(const esp_ota_select_entry_t* two) {
  bool v0 = otaEntryValid(&two[0]);
  bool v1 = otaEntryValid(&two[1]);
  if (!v0 && !v1) return -1;
  if (v0 && !v1) return 0;
  if (!v0 && v1) return 1;
  return two[0].ota_seq > two[1].ota_seq ? 0 : 1;
}

bool writeOtaEntry(const esp_partition_t* otaData, int sec, uint32_t seq, uint32_t state) {
  esp_ota_select_entry_t e;
  memset(&e, 0xFF, sizeof e);
  e.ota_seq = seq;
  memset(e.seq_label, 0xFF, sizeof e.seq_label);
  e.ota_state = state;
  e.crc = esp_rom_crc32_le(0xFFFFFFFFu, reinterpret_cast<const uint8_t*>(&e.ota_seq), 4);
  if (esp_partition_erase_range(otaData, static_cast<size_t>(sec) * kOtaSecSize, kOtaSecSize) != ESP_OK)
    return false;
  return esp_partition_write(otaData, static_cast<size_t>(sec) * kOtaSecSize, &e, sizeof e) == ESP_OK;
}

bool setBootSlot(const esp_partition_t* appPart) {
  const esp_partition_t* otaData = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
  if (!otaData) return false;
  const void* ptr = nullptr;
  spi_flash_mmap_handle_t h = 0;
  if (esp_partition_mmap(otaData, 0, otaData->size, SPI_FLASH_MMAP_DATA, &ptr, &h) != ESP_OK || !ptr)
    return false;
  esp_ota_select_entry_t two[2];
  memcpy(&two[0], ptr, sizeof(esp_ota_select_entry_t));
  memcpy(&two[1], static_cast<const uint8_t*>(ptr) + kOtaSecSize, sizeof(esp_ota_select_entry_t));
  spi_flash_munmap(h);

  const int active = otaActiveIndex(two);
  const int slot = static_cast<int>(appPart->subtype) - static_cast<int>(ESP_PARTITION_SUBTYPE_APP_OTA_0);
  if (slot < 0 || slot > 1) return false;
  const int next = (active < 0) ? 0 : (active ^ 1);
  uint32_t seq = two[active < 0 ? 0 : active].ota_seq;
  const uint32_t base = static_cast<uint32_t>((slot + 1) % 2);
  uint32_t i = 0;
  while (active >= 0 && seq > base + i * 2) ++i;
  const uint32_t newSeq = base + i * 2;
  if (active >= 0 && newSeq <= seq) return false;
  // Rollback-enabled bootloader: a fresh slot starts as NEW and must be
  // confirmed by the app on first boot (divota::confirmBoot).
  return writeOtaEntry(otaData, next, newSeq, 0u);
}

// Called from setup(): confirm the running slot so the bootloader does not roll
// it back on the next reset. Direct otadata reads are broken here, so go through
// mmap as well.



// Read the partition back and compare its SHA-256 with the digest the host
// announced. esp_ota_end()'s own image verification returned
// ESP_ERR_OTA_VALIDATE_FAILED on div.39 even though the transferred bytes
// matched and esp_partition_read() sees the right header; the bootloader runs
// its own image check at boot, so a read-back digest is the authoritative
// transfer check we enforce here.
bool flashShaMatches(const esp_partition_t* part, uint32_t size, const uint8_t want[32]) {
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts_ret(&ctx, 0);
  uint8_t buf[512];
  uint32_t off = 0;
  bool ok = true;
  while (off < size) {
    const size_t n = (size - off) < sizeof buf ? static_cast<size_t>(size - off) : sizeof buf;
    if (esp_partition_read(part, off, buf, n) != ESP_OK) {
      ok = false;
      break;
    }
    mbedtls_sha256_update_ret(&ctx, buf, n);
    off += static_cast<uint32_t>(n);
  }
  uint8_t got[32] = {0};
  if (ok) mbedtls_sha256_finish_ret(&ctx, got);
  mbedtls_sha256_free(&ctx);
  return ok && memcmp(got, want, 32) == 0;
}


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
    uint8_t out[4200];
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
    if (!match) {
      esp_ota_end(s_handle);
      s_handle = 0;
      sessionEnd(false);
      Serial.println("[ota] verify FAIL sha=bad");
      return true;
    }
    const esp_err_t eEnd = esp_ota_end(s_handle);
    s_handle = 0;
    if (eEnd != ESP_OK) {
      Serial.printf("[ota] warn end=%d (direct-read verify), using mmap verify\n",
                    static_cast<int>(eEnd));
    }
    if (!mmapShaMatches(s_part, s_total, s_want)) {
      sessionEnd(false);
      Serial.println("[ota] verify FAIL mmap sha");
      return true;
    }
    if (!setBootSlot(s_part)) {
      sessionEnd(false);
      Serial.println("[ota] err boot otadata");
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

void confirmBoot() {
  const esp_partition_t* otaData = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
  if (!otaData) return;
  const void* ptr = nullptr;
  spi_flash_mmap_handle_t h = 0;
  if (esp_partition_mmap(otaData, 0, otaData->size, SPI_FLASH_MMAP_DATA, &ptr, &h) != ESP_OK || !ptr)
    return;
  esp_ota_select_entry_t two[2];
  memcpy(&two[0], ptr, sizeof(esp_ota_select_entry_t));
  memcpy(&two[1], static_cast<const uint8_t*>(ptr) + kOtaSecSize, sizeof(esp_ota_select_entry_t));
  spi_flash_munmap(h);
  const int active = otaActiveIndex(two);
  if (active < 0) return;
  const uint32_t st = two[active].ota_state;
  if (st == 0u || st == 1u) {  // NEW / PENDING_VERIFY -> VALID
    (void)writeOtaEntry(otaData, active, two[active].ota_seq, 2u);
  }
}

}  // namespace divota
