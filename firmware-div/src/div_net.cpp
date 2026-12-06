#include "div_net.h"

#include <Arduino.h>
#include <Preferences.h>

#include "utils.h"
#include <SD.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <WiFi.h>
#include <string.h>

namespace divnet {
namespace {

constexpr const char* kApSsid = "DIV-R1";
constexpr uint32_t kStaTimeoutMs = 15000;
constexpr uint32_t kRetryMs = 30000;
constexpr const char* kNvs = "divnet";
constexpr const char* kPath = "/divnet.txt";  // SD: NVS/SPIFFS writes do not stick on this unit

char s_ssid[33] = {0};
char s_pass[65] = {0};
bool s_pending = false;
uint32_t s_startMs = 0;
uint32_t s_lastTryMs = 0;

bool validSsid(const char* s) {
  if (!s) return false;
  const size_t n = strlen(s);
  if (n < 1 || n > 32) return false;
  for (size_t i = 0; i < n; ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x20 || c == 0x7f) return false;
  }
  return true;
}

bool validPass(const char* s) {
  if (!s) return true;  // open network
  const size_t n = strlen(s);
  if (n == 0) return true;
  if (n < 8 || n > 63) return false;
  for (size_t i = 0; i < n; ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x20 || c == 0x7f) return false;
  }
  return true;
}

// NVS writes disappear on this unit (nvs_set_str returns OK, nvs_get_str returns
// NOT_FOUND) and the SPIFFS partition cannot be mounted, so the SD card holds
// the STA credentials. The card is already mounted for profiles at boot.
void loadCreds() {
  if (!isSDCardAvailable()) return;
  File f = SD.open(kPath, FILE_READ);
  if (!f) return;
  String a = f.readStringUntil('\n');
  String b = f.readStringUntil('\n');
  f.close();
  a.trim();
  b.trim();
  snprintf(s_ssid, sizeof s_ssid, "%s", a.c_str());
  snprintf(s_pass, sizeof s_pass, "%s", b.c_str());
}

void saveCreds() {
  if (!isSDCardAvailable()) {
    Serial.println("[net] sd unavailable, creds RAM only");
    return;
  }
  if (!s_ssid[0]) {
    SD.remove(kPath);
    return;
  }
  File f = SD.open(kPath, FILE_WRITE);
  if (!f) {
    Serial.println("[net] sd open failed, creds RAM only");
    return;
  }
  f.print(s_ssid);
  f.print('\n');
  f.print(s_pass);
  f.print('\n');
  f.close();
  Serial.printf("[net] saved ssid=%s\n", s_ssid);
}

void startSta() {
  if (!s_ssid[0]) return;
  WiFi.mode(WIFI_AP_STA);
  WiFi.begin(s_ssid, s_pass[0] ? s_pass : nullptr);
  s_pending = true;
  s_startMs = millis();
  s_lastTryMs = s_startMs;
  Serial.printf("[net] STA join \"%s\" (AP kept)\n", s_ssid);
}

void startAp() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(kApSsid, nullptr, 6, 0, 4);
}

}  // namespace

void preload() { loadCreds(); }

void begin() {
  loadCreds();
  WiFi.persistent(false);  // credentials are owned by divnet, not the WiFi lib
  WiFi.setAutoReconnect(true);
  if (s_ssid[0]) {
    // STA-first: AP+STA coexistence stalls large HTTP writes on this unit.
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);  // only valid when the BT controller is not enabled
    startSta();
  } else {
    startAp();
  }
  Serial.printf("[net] AP %s  sta=%s\n", kApSsid, s_ssid[0] ? s_ssid : "(none)");
}

void tick() {
  if (!s_ssid[0]) return;
  if (WiFi.status() == WL_CONNECTED) {
    s_pending = false;
    return;
  }
  const uint32_t now = millis();
  if (s_pending && now - s_startMs > kStaTimeoutMs) {
    s_pending = false;
    Serial.printf("[net] STA \"%s\" not connected, AP remains\n", s_ssid);
  }
  if (!s_pending && now - s_lastTryMs > kRetryMs) startSta();
}

bool join(const char* ssid, const char* pass, char* why, size_t whyN) {
  if (!validSsid(ssid)) {
    if (why && whyN) snprintf(why, whyN, "ssid");
    return false;
  }
  if (!validPass(pass)) {
    if (why && whyN) snprintf(why, whyN, "pass");
    return false;
  }
  snprintf(s_ssid, sizeof s_ssid, "%s", ssid);
  snprintf(s_pass, sizeof s_pass, "%s", pass ? pass : "");
  saveCreds();
  WiFi.disconnect(false, false);
  startSta();
  return true;
}

bool clear() {
  s_ssid[0] = '\0';
  s_pass[0] = '\0';
  s_pending = false;
  saveCreds();
  WiFi.disconnect(true, false);
  startAp();
  Serial.printf("[net] STA cleared, AP %s\n", kApSsid);
  return true;
}

void nvsTest() {
  Preferences w;
  const bool wb = w.begin("tstns", false);
  const size_t free = w.freeEntries();
  const size_t n = wb ? w.putString("k", "HELLO123") : 0;
  if (wb) w.end();
  Preferences r;
  const bool rb = r.begin("tstns", true);
  String v;
  if (rb) { v = r.getString("k", ""); r.end(); }
  Serial.printf("[net] nvstest write_begin=%d free=%u wrote=%u read_begin=%d val=%s\n",
                (int)wb, (unsigned)free, (unsigned)n, (int)rb, v.c_str());
  nvs_handle_t h;
  esp_err_t e = nvs_open("tst2", NVS_READWRITE, &h);
  Serial.printf("[net] nvs_open=%d\n", (int)e);
  if (e == ESP_OK) {
    e = nvs_set_str(h, "k", "HELLO");
    Serial.printf("[net] nvs_set=%d\n", (int)e);
    e = nvs_commit(h);
    Serial.printf("[net] nvs_commit=%d\n", (int)e);
    nvs_close(h);
    size_t len = 0;
    e = nvs_open("tst2", NVS_READONLY, &h);
    char buf[16] = {0};
    if (e == ESP_OK) {
      len = sizeof buf;
      e = nvs_get_str(h, "k", buf, &len);
      nvs_close(h);
    }
    Serial.printf("[net] nvs_get=%d val=%s\n", (int)e, buf);
  }
}

bool hasCreds() { return s_ssid[0] != '\0'; }
const char* ssid() { return s_ssid; }

}  // namespace divnet
