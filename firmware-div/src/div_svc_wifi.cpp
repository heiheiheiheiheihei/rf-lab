// wifi.scan — non-blocking AP scan service. The console softAP must stay up for
// the whole scan (contract docs/06-div-ui-contract.md §2.4 radio group, §3.3-3.6
// state/event/cmd/ack, §5.3.1 wifi.scan row); design firmware-div/docs/mvp1-design.md §2-§3.
//
// Upstream reuse (firmware-div/src/wifi.cpp, namespace WifiScan — reading only,
// no TFT drawing):
//   * async scan + poll:   WiFi.scanNetworks(true, true, false, dwell) then
//                          WiFi.scanComplete()  (WifiScan::bgWifiScanTask ~2029,
//                          WifiScan::staWifiScanSync ~2107)
//   * dwell clamp:         wifiStaScanMsPerChannel() ~21 (WIFI_SCAN_ACTIVE_MS 120..1500)
//   * row copy:            WiFi.SSID(i)/RSSI(i)/channel(i)/encryptionType(i)
//                          (WifiScan::loadApListFromWifiCache ~2127)
//   * cancel:              (void)esp_wifi_scan_stop() (stopBgWifiScanIfRunning ~2021)
//   * auth naming:         authShort() ~6752 (wifi_auth_mode_t -> short ASCII)
#include "div_services.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <stdio.h>
#include <string.h>

#include "div_rt.h"
#include "div_svc.h"
#include "shared.h"

namespace divsvc {
namespace {

constexpr const char* kTool = "wifi.scan";
constexpr const char* kAction = "scan";
constexpr const char* kOwner = "wifi.scan";
constexpr uint8_t kMaxAps = 32;
// Active-scan dwell per channel. Arduino core derives its result-retrieval window
// from this value (_scanTimeout = dwell * 20 => 4 s at 200 ms), so keep the scan
// well inside it: 13 channels * 200 ms ~= 2.6 s nominal.
constexpr uint32_t kDwellMs = 200;
constexpr uint32_t kSettleMs = 300;   // AP->APSTA driver restart settle
// Hard bound for the whole run; also bounds the group hold when a stop is lost.
constexpr uint32_t kDeadlineMs = 8000;
// How long a cancelled scan may keep reporting WIFI_SCAN_RUNNING before we close it.
constexpr uint32_t kStopGraceMs = 600;

enum Phase : uint8_t { PH_IDLE = 0, PH_START, PH_SCAN, PH_DONE, PH_ERROR };

ApRow s_rows[kMaxAps];
uint8_t s_n = 0;
uint16_t s_busiest = 0;
Phase s_phase = PH_IDLE;
uint32_t s_cseq = 0;
uint32_t s_startMs = 0;
uint32_t s_stopMs = 0;
bool s_stopReq = false;
wifi_mode_t s_prevMode = WIFI_AP;

const char* phaseName() {
  switch (s_phase) {
    case PH_START: return "starting";
    case PH_SCAN: return "scanning";
    case PH_DONE: return "done";
    case PH_ERROR: return "error";
    default: return "idle";
  }
}

// Short ASCII auth names — same mapping as upstream WifiScan::authShort().
const char* authName(wifi_auth_mode_t mode) {
  switch (mode) {
    case WIFI_AUTH_OPEN: return "OPEN";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA*";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "ENT";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA3*";
    default: return "?";
  }
}

void clipCopy(char* dst, size_t cap, const char* src, size_t maxChars) {
  if (!dst || cap == 0) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t n = strlen(src);
  if (n > maxChars) n = maxChars;
  if (n >= cap) n = cap - 1;
  memcpy(dst, src, n);
  dst[n] = '\0';
}

// AP stays up: scanNetworks() internally does WiFi.enableSTA(true), which from
// WIFI_AP already yields WIFI_AP_STA, but be explicit so the mode is never dropped.
void enterApSta() {
  s_prevMode = WiFi.getMode();
  if (s_prevMode != WIFI_AP && s_prevMode != WIFI_STA && s_prevMode != WIFI_AP_STA)
    s_prevMode = WIFI_AP;
  WiFi.mode(WIFI_AP_STA);
}

void restoreMode() {
  WiFi.mode(s_prevMode);
  Serial.printf("[svc] wifi.scan mode=%d ap_ip=%s\n", static_cast<int>(s_prevMode),
                WiFi.softAPIP().toString().c_str());
}

// Copy the first n scan results into the static table, strongest first.
void copyRows(int n) {
  if (n < 0) n = 0;
  if (n > kMaxAps) n = kMaxAps;
  uint16_t perCh[15] = {0};
  s_n = 0;
  for (int i = 0; i < n; ++i) {
    ApRow& r = s_rows[s_n];
    const String ssid = WiFi.SSID(i);
    clipCopy(r.ssid, sizeof r.ssid, ssid.c_str(), sizeof r.ssid - 1);
    r.rssi = static_cast<int16_t>(WiFi.RSSI(i));
    r.ch = static_cast<uint16_t>(WiFi.channel(i));
    clipCopy(r.auth, sizeof r.auth, authName(WiFi.encryptionType(i)), sizeof r.auth - 1);
    if (r.ch >= 1 && r.ch <= 14) ++perCh[r.ch];
    ++s_n;
  }
  // Insertion sort, RSSI descending (32 rows max, one pass per finished scan).
  for (uint8_t i = 1; i < s_n; ++i) {
    ApRow key = s_rows[i];
    int j = static_cast<int>(i) - 1;
    while (j >= 0 && s_rows[j].rssi < key.rssi) {
      s_rows[j + 1] = s_rows[j];
      --j;
    }
    s_rows[j + 1] = key;
  }
  // Busiest channel (most APs) for the TFT/web detail line.
  uint16_t best = 0;
  s_busiest = 0;
  for (uint16_t c = 1; c <= 14; ++c) {
    if (perCh[c] > best) {
      best = perCh[c];
      s_busiest = c;
    }
  }
}

void releaseAll() {
  WiFi.scanDelete();
  restoreMode();
  divrt::release(kOwner);
}

void finishOk(bool stopped) {
  const uint32_t ms = millis() - s_startMs;
  char data[24];
  snprintf(data, sizeof data, "{\"aps\":%u}", static_cast<unsigned>(s_n));
  char line[120];
  snprintf(line, sizeof line, "OK scan aps=%u ch=%u%s", static_cast<unsigned>(s_n),
           static_cast<unsigned>(s_busiest), stopped ? " stopped" : "");
  releaseAll();
  s_phase = PH_DONE;
  s_stopReq = false;
  divrt::emitDone(kTool, kAction, s_cseq, 1, divcore::OK, line, data, ms);
  Serial.printf("[svc] wifi.scan done aps=%u ch=%u ms=%u\n", static_cast<unsigned>(s_n),
                static_cast<unsigned>(s_busiest), static_cast<unsigned>(ms));
}

void finishErr(uint16_t code, const char* why) {
  const uint32_t ms = millis() - s_startMs;
  char line[120];
  snprintf(line, sizeof line, "ERR scan %s", why ? why : "failed");
  releaseAll();
  s_phase = PH_ERROR;
  s_stopReq = false;
  divrt::emitDone(kTool, kAction, s_cseq, 0, code, line, "{\"aps\":0}", ms);
  Serial.printf("[svc] wifi.scan err code=%u %s\n", static_cast<unsigned>(code),
                why ? why : "");
}

uint16_t startScan(const divcore::CmdIn& cmd, const char** busyGroup) {
  if (s_phase == PH_SCAN || s_phase == PH_START) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;   // one scan at a time; the ack pairs with the run
  }
  if (!divrt::acquire(divrt::GRP_RADIO, kOwner)) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  enterApSta();
  WiFi.scanDelete();
  // Starting esp_wifi_scan_start in the same tick as the AP->APSTA switch fails
  // (measured 2026-12-06: scan_done with WIFI_SCAN_FAILED after ~4 s, while a
  // synchronous APSTA scan after a 300 ms settle returns 16 APs). The switch
  // restarts the driver; let it settle across ticks instead of blocking.
  s_cseq = cmd.cseq;
  s_startMs = millis();
  s_stopReq = false;
  s_stopMs = 0;
  s_phase = PH_START;
  divrt::setTool(kTool, "scanning");
  Serial.printf("[svc] wifi.scan start dwell=%u mode=%d\n", static_cast<unsigned>(kDwellMs),
                static_cast<int>(WiFi.getMode()));
  return divcore::OK;
}

bool owns_(const char* tool) { return tool && strncmp(tool, "wifi.", 5) == 0; }

void begin_() {}

void tick_(uint32_t now) {
  if (s_phase == PH_START) {
    if (s_stopReq) {
      copyRows(0);
      finishOk(true);
      return;
    }
    if (now - s_startMs < kSettleMs) return;
    const int16_t ret = WiFi.scanNetworks(true, true, false, kDwellMs);
    if (ret != WIFI_SCAN_RUNNING && ret < 0) {
      finishErr(divcore::HW_FAULT, "scan start failed");
      return;
    }
    s_startMs = millis();
    s_phase = PH_SCAN;
    return;
  }
  if (s_phase != PH_SCAN) return;
  // A legacy TFT feature takes the radio/TFT without telling us; give up instead
  // of fighting it for the WiFi driver.
  if (feature_active) {
    // Keep the previous table: it is still the last known good scan.
    finishErr(divcore::BUSY, "aborted legacy");
    return;
  }
  const int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    if (s_stopReq) {
      if (now - s_stopMs > kStopGraceMs) {
        // Cancelled and the driver never posted its results: report an empty list.
        copyRows(0);
        finishOk(true);
      }
      return;
    }
    if (now - s_startMs > kDeadlineMs) finishErr(divcore::TIMEOUT, "timeout");
    return;
  }
  if (n == WIFI_SCAN_FAILED) {
    finishErr(divcore::HW_FAULT, "scan failed");
    return;
  }
  copyRows(n);
  finishOk(s_stopReq);
}

uint16_t dispatch_(const divcore::CmdIn& cmd, char* why, size_t whyN,
                   const char** busyGroup) {
  if (strcmp(cmd.tool, kTool) != 0) {
    // 37 tools are still LEGACY-served: they have no command surface yet.
    if (why && whyN) snprintf(why, whyN, "legacy");
    return divcore::UNSUPPORTED;
  }
  if (strcmp(cmd.action, "stop") == 0) {
    // Idempotent: always OK. Only a running scan is cancelled.
    if ((s_phase == PH_SCAN || s_phase == PH_START) && !s_stopReq) {
      s_stopReq = true;
      s_stopMs = millis();
      // Non-blocking cancel; the done result is fetched by tick_().
      (void)esp_wifi_scan_stop();
      Serial.println("[svc] wifi.scan stop requested");
    } else if (s_phase != PH_SCAN && s_phase != PH_START) {
      // idempotent stop on an idle tool: never leave a stale group hold behind
      const char* o = divrt::owner();
      if (o && o[0] && strcmp(o, kOwner) == 0) divrt::release(kOwner);
      // Never stomp another tool's header: only clear the state we own.
      if (strcmp(divcore::state().tool.id, kTool) == 0) {
        divrt::setTool(kTool, "idle");
        s_phase = PH_IDLE;
      }
    }
    return divcore::OK;
  }
  if (strcmp(cmd.action, "scan") != 0) {
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }
  return startScan(cmd, busyGroup);
}

size_t status_(const char* tool, char* out, size_t n) {
  if (!out || n == 0) return 0;
  if (tool && strcmp(tool, kTool) != 0) {
    // Other wifi.* tools are still LEGACY-served: mirror an idle state.
    const int len = snprintf(out, n, "{\"state\":\"idle\"}");
    return len < 0 ? 0 : static_cast<size_t>(len);
  }
  const int len = snprintf(out, n, "{\"state\":\"%s\",\"aps\":%u,\"ch\":%u}", phaseName(),
                           static_cast<unsigned>(s_n), static_cast<unsigned>(s_busiest));
  return len < 0 ? 0 : static_cast<size_t>(len);
}

}  // namespace

const Service kWifiService = {"wifi", owns_, begin_, tick_, dispatch_, status_};

int wifiRows() { return s_n; }

const ApRow* wifiRow(int i) {
  if (i < 0 || i >= static_cast<int>(s_n)) return nullptr;
  return &s_rows[i];
}

}  // namespace divsvc
