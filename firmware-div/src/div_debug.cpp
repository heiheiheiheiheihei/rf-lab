#include "div_debug.h"

#include "div_services.h"
#include "div_ble.h"
#include "div_rt.h"
#include "div_ota.h"

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_flash.h>
#include <TFT_eSPI.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_shell.h"

extern TFT_eSPI tft;

namespace divdebug {
namespace {

// Normal serial commands stay within the contract's 512-byte line bound.
// OTA data lines carry base64 of a 4 KiB chunk (~5.5 KB), so the larger line
// buffer is allocated only while an OTA session is active.
constexpr size_t kSerialLineMax = 512;
constexpr size_t kOtaLineMax = 8192;
char s_line[kSerialLineMax + 1];
char* s_otaLine = nullptr;
size_t s_len = 0;
bool s_lineOverflow = false;

void syncLineBuffer() {
  if (divota::active()) {
    if (!s_otaLine) {
      s_otaLine = static_cast<char*>(malloc(kOtaLineMax));
      if (!s_otaLine) Serial.println("[console] ota line alloc failed");
    }
  } else if (s_otaLine) {
    free(s_otaLine);
    s_otaLine = nullptr;
  }
}

void snap() {
  const int16_t W = 240;
  const int16_t H = 320;
  Serial.printf("SNAP %d %d\n", W, H);
  uint16_t row[W];
  uint16_t run = 0;
  uint32_t count = 0;
  bool first = true;
  for (int16_t y = 0; y < H; ++y) {
    tft.readRect(0, y, W, 1, row);
    for (int16_t x = 0; x < W; ++x) {
      // readRect() returns ILI9341 16-bit data with the bytes swapped; undo it
      // so the host sees plain RGB565 matching ui_tokens.h.
      const uint16_t raw = row[x];
      const uint16_t px = static_cast<uint16_t>((raw >> 8) | (raw << 8));
      if (first) {
        run = px;
        count = 1;
        first = false;
      } else if (px == run && count < 65535) {
        ++count;
      } else {
        Serial.printf("%04X%04X\n", run, static_cast<unsigned>(count));
        run = px;
        count = 1;
      }
    }
    if ((y & 63) == 63) delay(1);
  }
  if (!first) Serial.printf("%04X%04X\n", run, static_cast<unsigned>(count));
  Serial.println("SNAP END");
}

void info() {
  char buf[160];
  shellInfo(buf, sizeof buf);
  Serial.printf("UI %s\n", buf);
  Serial.printf("BLE conn=%d mtu=%u adv=%d heap=%u\n", divble::connected() ? 1 : 0,
                static_cast<unsigned>(divble::mtu()), divble::advertising() ? 1 : 0,
                static_cast<unsigned>(ESP.getFreeHeap()));
}

// ── serial JSON transport (bench path) ──────────────────────────────────────
// Driving the DIV from a host means either BLE (needs a phone) or the TFT (needs
// screenshots). Neither is scriptable, so `SERIAL JSON` turns the USB console
// into the same envelope channel the BLE link uses: host sends one JSON command
// per line, the device answers with ack/event envelopes, one per line. Same
// divcore parse/validate/dispatch path as BLE, so nothing can drift.
// The physical USB cable is the trust boundary here, exactly like UI TAP.
bool s_json = false;
uint32_t s_jsonSince = 0;

void serialJsonAck(const char* line, uint16_t code, const char* why) {
  static divcore::CmdIn cmd;
  memset(&cmd, 0, sizeof cmd);
  char whyParse[48] = "";
  uint16_t pcode = divcore::parseCmd(line, &cmd, whyParse, sizeof whyParse);
  const char* reason = whyParse;
  uint16_t fcode = pcode;
  if (pcode == divcore::OK) {
    const char* busy = nullptr;
    fcode = divcore::validateCmd(cmd, divrt::caps(), nullptr, whyParse, sizeof whyParse);
    if (fcode == divcore::OK) fcode = divsvc::dispatch(cmd, whyParse, sizeof whyParse, &busy);
    reason = whyParse;
  }
  char buf[320];
  divcore::Json j(buf, sizeof buf);
  const divcore::ToolDef* td = pcode == divcore::OK ? divcore::findTool(cmd.tool) : nullptr;
  const divcore::ActionDef* ad = (td && td) ? divcore::findAction(*td, cmd.action) : nullptr;
  const int accepted = (!(ad && ad->stop) && fcode == divcore::OK) ? 1 : 0;
  if (pcode == divcore::OK) {
    divcore::ackJson(j, cmd, fcode, accepted, nullptr, 0, reason);
  } else {
    j.raw("{\"t\":\"ack\",\"ok\":0,\"code\":"); j.unum(fcode);
    j.raw(",\"line\":"); j.str(reason ? reason : "");
    j.ch('}');
  }
  if (j.ok && j.len) Serial.println(buf);
}

void serialJsonEvents() {
  const uint32_t latest = divcore::eventsCursor();
  if (latest == s_jsonSince) return;
  const int n = divcore::eventsCount();
  for (int i = 0; i < n; ++i) {
    const divcore::Event* ev = divcore::eventsAt(i);
    if (!ev || (s_jsonSince && ev->seq <= s_jsonSince)) continue;
    char buf[512];
    divcore::Json j(buf, sizeof buf);
    if (divcore::eventJson(j, *ev) == 0 || !j.ok) continue;
    Serial.println(buf);
  }
  s_jsonSince = latest;
}

void handle(char* cmd) {
  // cmd is a mutable NUL-terminated line.
  while (*cmd == ' ') ++cmd;
  if (strcmp(cmd, "SERIAL JSON") == 0) {
    s_json = true;
    s_jsonSince = divcore::eventsCursor();
    const divcore::HelloInfo h = divrt::hello();
    Serial.printf("{\"t\":\"serial\",\"json\":1,\"fw\":\"%s\",\"build\":\"%s\"}\n",
                  h.fw, h.build);
    return;
  }
  if (strcmp(cmd, "SERIAL OFF") == 0) {
    s_json = false;
    Serial.println("SERIAL OK off");
    return;
  }
  if (cmd[0] == '{') {
    serialJsonAck(cmd, divcore::OK, nullptr);
    return;
  }
  if (divota::handle(cmd)) return;
  if (strncmp(cmd, "BAUD ", 5) == 0) {
    const unsigned long rate = strtoul(cmd + 5, nullptr, 10);
    if (rate >= 9600 && rate <= 3000000) {
      Serial.printf("[baud] ok %lu\n", rate);
      Serial.flush();
      delay(20);
      Serial.updateBaudRate(rate);
    } else {
      Serial.println("[baud] bad");
    }
    return;
  }
  if (strcmp(cmd, "UI PING") == 0) {
    Serial.println("UI PONG");
  } else if (strcmp(cmd, "UI INFO") == 0) {
    info();
  } else if (strcmp(cmd, "UI HOME") == 0) {
    shellHome();
    Serial.println("UI OK home");
  } else if (strcmp(cmd, "UI SNAP") == 0) {
    snap();
  } else if (strcmp(cmd, "BLE INFO") == 0) {
    Serial.printf("BLE conn=%d mtu=%u itvl=%ums q=%lu drop=%lu adv=%d heap=%u\n",
                  divble::connected() ? 1 : 0,
                  static_cast<unsigned>(divble::mtu()),
                  static_cast<unsigned>(divble::connIntervalMs()),
                  static_cast<unsigned long>(divble::txQueued()),
                  static_cast<unsigned long>(divble::txDropped()),
                  divble::advertising() ? 1 : 0,
                  static_cast<unsigned>(ESP.getFreeHeap()));
  } else if (strncmp(cmd, "UI KEY ", 7) == 0) {
    const char* k = cmd + 7;
    char key = 0;
    if (strcmp(k, "UP") == 0) key = 'U';
    else if (strcmp(k, "DOWN") == 0) key = 'D';
    else if (strcmp(k, "LEFT") == 0) key = 'L';
    else if (strcmp(k, "RIGHT") == 0) key = 'R';
    else if (strcmp(k, "SELECT") == 0) key = 'S';
    if (key) {
      shellInjectKey(key);
      Serial.printf("UI OK key %c\n", key);
    } else {
      Serial.println("UI ERR key");
    }
  } else if (strncmp(cmd, "UI TAP ", 7) == 0) {
    int x = 0, y = 0;
    if (sscanf(cmd + 7, "%d %d", &x, &y) == 2) {
      shellInjectTap(static_cast<int16_t>(x), static_cast<int16_t>(y));
      Serial.printf("UI OK tap %d %d\n", x, y);
    } else {
      Serial.println("UI ERR tap");
    }
  } else if (strcmp(cmd, "WIFI ROWS") == 0) {
    const int n = divsvc::wifiRows();
    for (int i = 0; i < n; ++i) {
      const divsvc::ApRow* r = divsvc::wifiRow(i);
      if (!r) continue;
      Serial.printf("[wifi] %d %s ch=%u rssi=%d bssid=%02X:%02X:%02X:%02X:%02X:%02X auth=%s\n",
                    i, r->ssid, static_cast<unsigned>(r->ch),
                    static_cast<int>(r->rssi), r->bssid[0], r->bssid[1], r->bssid[2],
                    r->bssid[3], r->bssid[4], r->bssid[5], r->auth);
    }
    Serial.printf("[wifi] rows=%d\n", n);
  } else if (strcmp(cmd, "SUBGHZ PROBE") == 0) {
    divsvc::subghzDebugProbe();
  } else if (strcmp(cmd, "SUBGHZ KICK") == 0) {
    divsvc::subghzDebugKick();
  } else if (strcmp(cmd, "SUBGHZ EDGES") == 0) {
    divsvc::subghzDebugEdges();
  } else if (strcmp(cmd, "SUBGHZ TXTEST") == 0) {
    divsvc::subghzDebugTx();
  } else if (strncmp(cmd, "SUBGHZ AGC ", 12) == 0) {
    const unsigned v = static_cast<unsigned>(strtoul(cmd + 12, nullptr, 16));
    divsvc::subghzSetAgc(static_cast<uint8_t>(v & 0xFF));
    Serial.printf("[sg] agc2=0x%02X\n", v & 0xFFu);
  } else if (strcmp(cmd, "SUBGHZ RAWRP") == 0) {
    static bool raw = false;
    raw = !raw;
    divsvc::subghzSetRawReplay(raw);
    Serial.printf("[sg] rawreplay=%d\n", raw ? 1 : 0);
  } else if (strncmp(cmd, "SUBGHZ NOSAVE", 13) == 0) {
    // Idempotent: "SUBGHZ NOSAVE ON|OFF" (bare form sets ON). The old toggle
    // flipped on every call, so two scripts in a row silently re-enabled SD
    // saves and the capture appeared to hang (measured 2026-12-13).
    const char* arg = cmd + 13;
    while (*arg == ' ') ++arg;
    const bool on = !(arg[0] == 'O' && arg[1] == 'F' && arg[2] == 'F');
    divsvc::subghzSetNoSave(on);
    Serial.printf("[sg] nosave=%d\n", on ? 1 : 0);
  } else if (strncmp(cmd, "SUBGHZ RSSI ", 12) == 0) {
    float mhz = 0.0f, bw = 0.0f;
    const int n = sscanf(cmd + 12, "%f %f", &mhz, &bw);
    divsvc::subghzDebugRssi(mhz, n >= 2 ? bw : 0.0f);
  } else if (strncmp(cmd, "SUBGHZ PROFILE", 14) == 0) {
    divsvc::subghzDebugProfile(cmd + 14);
  } else if (strncmp(cmd, "SUBGHZ CODE ", 12) == 0) {
    divsvc::subghzDebugCode(cmd + 12);
  } else if (strncmp(cmd, "SUBGHZ READ ", 12) == 0) {
    divsvc::subghzDebugRead(cmd + 12);
  } else if (strncmp(cmd, "SUBGHZ SAVE ", 12) == 0) {
    divsvc::subghzDebugSave(cmd + 12);
  } else if (strncmp(cmd, "SUBGHZ FSUB ", 12) == 0) {
    divsvc::subghzDebugFsub(cmd + 12);
  } else if (strncmp(cmd, "SUBGHZ SUBLOAD ", 15) == 0) {
    divsvc::subghzDebugSubload(cmd + 15);
  } else if (strncmp(cmd, "SUBGHZ DECODE", 13) == 0) {
    // Optional repeat count lets a single captured/.sub frame satisfy Flipper's
    // duplicate-frame confirmation without a second radio capture.
    int rep = 1;
    if (sscanf(cmd + 13, "%d", &rep) != 1) rep = 1;
    if (rep < 1) rep = 1;
    if (rep > 8) rep = 8;
    divsvc::subghzDebugDecode(static_cast<uint8_t>(rep));
  } else if (strncmp(cmd, "FLASH ", 6) == 0) {
    // Debug: compare the app-side reads (esp_partition_read / esp_flash_read)
    // with what esptool sees, to diagnose the OTA image-verify failure.
    unsigned long addr = strtoul(cmd + 6, nullptr, 16);
    const esp_partition_t* p1 = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, "app1");
    uint8_t b1[16] = {0}, b2[16] = {0};
    const esp_err_t e1 = p1 ? esp_partition_read(p1, 0, b1, 16) : ESP_ERR_NOT_FOUND;
    const esp_err_t e2 = esp_flash_read(NULL, b2, addr, 16);
    char h1[40] = "", h2[40] = "";
    for (int i = 0; i < 16; ++i) {
      snprintf(h1 + i * 2, 3, "%02X", b1[i]);
      snprintf(h2 + i * 2, 3, "%02X", b2[i]);
    }
    Serial.printf("[flash] part=%s e=%d part_read=%s esp_flash_read(%lx)=%d %s\n",
                  p1 ? p1->label : "?", static_cast<int>(e1), h1, addr, static_cast<int>(e2), h2);
    if (p1) {
      const void* ptr = nullptr;
      spi_flash_mmap_handle_t h = 0;
      const esp_err_t e3 = esp_partition_mmap(p1, 0, 16, SPI_FLASH_MMAP_DATA, &ptr, &h);
      char h3[40] = "";
      if (e3 == ESP_OK && ptr) {
        for (int i = 0; i < 16; ++i) snprintf(h3 + i * 2, 3, "%02X", static_cast<const uint8_t*>(ptr)[i]);
        spi_flash_munmap(h);
      }
      Serial.printf("[flash] mmap=%d %s\n", static_cast<int>(e3), h3);
    }
  } else if (strncmp(cmd, "UI TOOL ", 8) == 0) {
    if (shellOpenTool(cmd + 8)) Serial.printf("UI OK tool %s\n", cmd + 8);
    else Serial.println("UI ERR tool");
  } else if (cmd[0]) {
    Serial.printf("UI ERR cmd %s\n", cmd);
  }
}

}  // namespace

void tick() {
  if (s_json) serialJsonEvents();
  if (!shellActive() && !s_json) {
    s_len = 0;
    if (!divota::active() && s_otaLine) {
      free(s_otaLine);
      s_otaLine = nullptr;
    }
    return;
  }
  syncLineBuffer();
  char* line = (divota::active() && s_otaLine) ? s_otaLine : s_line;
  size_t cap = (divota::active() && s_otaLine) ? kOtaLineMax : sizeof s_line;
  while (Serial.available()) {
    const char c = static_cast<char>(Serial.read());
    if (c == '\n' || c == '\r') {
      if (s_len && !s_lineOverflow) {
        line[s_len] = '\0';
        handle(line);
      } else if (s_lineOverflow) {
        Serial.println("[console] line too long");
      }
      s_len = 0;
      s_lineOverflow = false;
      syncLineBuffer();
      line = (divota::active() && s_otaLine) ? s_otaLine : s_line;
      cap = (divota::active() && s_otaLine) ? kOtaLineMax : sizeof s_line;
    } else if (!s_lineOverflow) {
      if (s_len + 1 < cap) {
        line[s_len++] = c;
      } else {
        s_lineOverflow = true;
      }
    }
  }
}

}  // namespace divdebug
