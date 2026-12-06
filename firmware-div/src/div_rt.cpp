#include "div_rt.h"

#include "div_net.h"
#include "div_ble.h"

#include <Arduino.h>
#include <WiFi.h>
#include <string.h>

#include "div_http.h"
#include "div_services.h"
#include "SettingsStore.h"
#include "shared.h"
#include "ui_shell.h"

extern bool sdCardPresent;

namespace divrt {
namespace {

uint32_t g_caps = 0;
uint8_t g_held = 0;
// Per-group owner so releasing GRP_SPI does not free another owner's GRP_RADIO.
char g_group_owner[3][48] = {{0}, {0}, {0}};
uint32_t g_boot_ms = 0;
uint32_t g_last_slow = 0;

void updateSlow() {
  divcore::State& s = divcore::state();
  s.uptime_ms = millis();
  s.sys.heap_free_b = ESP.getFreeHeap();
  s.sys.heap_min_b = ESP.getMinFreeHeap();
  s.sys.heap_max_block_b = ESP.getMaxAllocHeap();
  s.sys.sd_mounted = sdCardPresent ? 1 : 0;
  s.sys.sd_mount_hz = sdCardPresent ? 1000000 : 0;
  s.net.ap_on = (WiFi.getMode() & WIFI_AP) ? 1 : 0;
  s.net.sta_connected = (WiFi.status() == WL_CONNECTED) ? 1 : 0;
  s.net.has_creds = divnet::hasCreds() ? 1 : 0;
  if (s.net.sta_connected) {
    snprintf(s.net.sta_ip, sizeof s.net.sta_ip, "%s", WiFi.localIP().toString().c_str());
    s.net.rssi = static_cast<int16_t>(WiFi.RSSI());
    s.net.mode = s.net.ap_on ? "apsta" : "sta";
  } else if (s.net.ap_on) {
    snprintf(s.net.ap_ip, sizeof s.net.ap_ip, "%s", WiFi.softAPIP().toString().c_str());
    s.net.sta_ip[0] = '\0';
    s.net.mode = "ap";
    s.net.rssi = 0;
  } else {
    s.net.sta_ip[0] = '\0';
    s.net.mode = "off";
    s.net.rssi = 0;
  }
}

}  // namespace

uint8_t groupsFor(const char* id) {
  if (!id) return 0;
  if (strncmp(id, "wifi.", 5) == 0) return GRP_RADIO;
  if (strncmp(id, "ble.", 4) == 0) {
    // BLE jammer actually drives the three NRF24 radios (contract §5.3.1).
    if (strcmp(id, "ble.jammer") == 0) return GRP_SPI | GRP_IR;
    return GRP_RADIO;
  }
  if (strncmp(id, "nrf.", 4) == 0) {
    if (strcmp(id, "nrf.scanner") == 0) return GRP_SPI | GRP_IR;
    return GRP_SPI;
  }
  if (strncmp(id, "subghz.", 7) == 0) return GRP_SPI;
  if (strncmp(id, "ir.", 3) == 0) return GRP_IR;
  return 0;
}

static TaskHandle_t s_netTask = nullptr;
// Static stack: the dynamic allocation failed in AP+BLE mode and could also
// fail after heap fragmentation, so the STA HTTP task owns its stack in BSS.
static StackType_t s_netStack[12288 / sizeof(StackType_t)];
static StaticTask_t s_netTcb;

static void netTaskMain(void*) {
  for (;;) {
    divhttp::tick();
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

void begin() {
  divcore::State& s = divcore::state();
  memset(&s, 0, sizeof s);
  s.net.mode = "ap";
  s.net.ap_on = 1;
  s.net.has_creds = divnet::hasCreds() ? 1 : 0;
  snprintf(s.net.ap_ssid, sizeof s.net.ap_ssid, "DIV-R1");
  snprintf(s.net.ap_ip, sizeof s.net.ap_ip, "192.168.4.1");
  s.ble.on = 1;
  s.ble.conn = divble::connected() ? 1 : 0;
  s.ble.pin_set = 1;
  snprintf(s.ble.name, sizeof s.ble.name, "DIV-R1");
  s.sys.psram_b = 0;
  s.sys.boot_ms = millis();
  g_boot_ms = millis();
  s.tool.state = "idle";
  s.last.kind = "";

  // Caps baseline from R1 evidence; SD follows the runtime latch, battery/gps/
  // rfid stay absent until a new evidence file says otherwise.
  g_caps = divcore::CAP_DISPLAY | divcore::CAP_TOUCH | divcore::CAP_PCF |
           divcore::CAP_I2C | divcore::CAP_IR | divcore::CAP_LED |
           divcore::CAP_CC1101 | divcore::CAP_NRF24 | divcore::CAP_WIFI |
           divcore::CAP_BLE | divcore::CAP_HTTP | divcore::CAP_SSE |
           divcore::CAP_SERIAL;
  if (sdCardPresent) g_caps |= divcore::CAP_SD;

  // The upstream background scanners switch the radio to WIFI_STA every 15 s,
  // which would drop the console AP. The console owns the radio outside legacy
  // features, so disable them in RAM only (do not persist a user setting).
  settings().autoWifiScan = false;
  settings().autoBleScan = false;

  divnet::begin();
  updateSlow();
  divsvc::beginAll();
  divhttp::begin();
  // HTTP task only in STA mode (BLE stack is off there). In AP mode BLE is on
  // and the task either cannot be created or its writes stall, so the shell
  // loop keeps driving HTTP (proven stable by the device check).
  if (!s_netTask && divnet::hasCreds()) {
    s_netTask = xTaskCreateStaticPinnedToCore(netTaskMain, "div-net",
                                              sizeof(s_netStack) / sizeof(s_netStack[0]),
                                              nullptr, 3, s_netStack, &s_netTcb, 0);
    if (s_netTask) Serial.printf("[net] http task up (core 0, static %u B)\n",
                                 static_cast<unsigned>(sizeof s_netStack));
    else Serial.println("[net] http task FAILED, falling back to shell tick");
  } else {
    Serial.println("[net] AP mode: HTTP on shell task");
  }
  if (divnet::hasCreds()) {
    // STA + BLE coexistence kills the WiFi link under sustained TX on this unit.
    // With credentials the console runs STA-only, so the BLE console is off.
    s.ble.on = 0;
    Serial.println("[net] STA mode: BLE console disabled");
  } else {
    divble::begin();
  }
  Serial.printf("[div] console http://%s/ caps=0x%x\n",
                WiFi.softAPIP().toString().c_str(), static_cast<unsigned>(g_caps));
}

void tick() {
  const uint32_t now = millis();
  if (!s_netTask) divhttp::tick();  // fallback when the task could not start (AP+BLE heap)
  divhttp::shellPump();
  divsvc::tickAll(now);
  divnet::tick();
  divble::tick();
  if (now - g_last_slow >= 1000) {
    g_last_slow = now;
    updateSlow();
  }
}

uint32_t caps() { return g_caps; }
bool httpTaskActive() { return s_netTask != nullptr; }
bool sdPresent() { return sdCardPresent; }

namespace {
void publishGroups() {
  divcore::State& s = divcore::state();
  s.rf.mask = g_held;
  s.rf.busy = g_held ? 1 : 0;
  s.rf.owner[0] = '\0';
  for (int i = 0; i < 3; ++i) {
    if (!(g_held & (1u << i)) || !g_group_owner[i][0]) continue;
    if (s.rf.owner[0]) strncat(s.rf.owner, ",", sizeof(s.rf.owner) - strlen(s.rf.owner) - 1);
    strncat(s.rf.owner, g_group_owner[i], sizeof(s.rf.owner) - strlen(s.rf.owner) - 1);
  }
}
}  // namespace

bool acquire(uint8_t groups, const char* ownerId) {
  if (!groups) return true;
  if (g_held & groups) return false;
  for (int i = 0; i < 3; ++i) {
    if (!(groups & (1u << i))) continue;
    snprintf(g_group_owner[i], sizeof g_group_owner[i], "%s", ownerId ? ownerId : "");
  }
  g_held |= groups;
  publishGroups();
  return true;
}

void release(const char* ownerId) {
  for (int i = 0; i < 3; ++i) {
    if (!(g_held & (1u << i))) continue;
    if (ownerId && strcmp(ownerId, g_group_owner[i]) != 0) continue;
    g_held &= ~(1u << i);
    g_group_owner[i][0] = '\0';
  }
  publishGroups();
}

uint8_t heldGroups() { return g_held; }
const char* owner() { return divcore::state().rf.owner; }

const char* heldNames() {
  static char buf[48];
  buf[0] = '\0';
  if (g_held & GRP_RADIO) strcat(buf, "radio");
  if (g_held & GRP_SPI) { if (buf[0]) strcat(buf, ","); strcat(buf, "spi"); }
  if (g_held & GRP_IR) { if (buf[0]) strcat(buf, ","); strcat(buf, "ir"); }
  return buf;
}

void setTool(const char* id, const char* st, uint8_t armed, uint16_t progress,
             uint32_t elapsedMs) {
  divcore::State& s = divcore::state();
  snprintf(s.tool.id, sizeof s.tool.id, "%s", id ? id : "");
  s.tool.state = st ? st : "idle";
  s.tool.armed = armed;
  s.tool.progress = progress;
  s.tool.elapsed_ms = elapsedMs;
}

void emit(const char* kind, const char* tool, const char* action, uint32_t cseq,
          uint8_t ok, uint16_t code, const char* line, const char* data, uint32_t ms) {
  divcore::Event e;
  memset(&e, 0, sizeof e);
  e.kind = kind;
  e.cseq = cseq;
  snprintf(e.tool, sizeof e.tool, "%s", tool ? tool : "");
  snprintf(e.action, sizeof e.action, "%s", action ? action : "");
  e.ok = ok;
  e.code = code;
  e.ms = ms;
  snprintf(e.line, sizeof e.line, "%s", line ? line : "");
  snprintf(e.data, sizeof e.data, "%s", (data && data[0]) ? data : "{}");
  divcore::eventPush(e);
  divhttp::wake();
}

void emitDone(const char* tool, const char* action, uint32_t cseq, uint8_t ok,
              uint16_t code, const char* line, const char* data, uint32_t ms) {
  emit(ok ? "done" : "err", tool, action, cseq, ok, code, line, data, ms);
  setTool(tool, "idle", 0, 0, ms);
}

divcore::HelloInfo hello() {
  divcore::HelloInfo h;
  h.fw = DIV_VERSION;
  h.build = DIV_BUILD;
  h.ui = DIV_UI;
  h.target = "div";
  h.board = "esp32-div-v2";
  h.caps = g_caps;
  h.caps_measured = "2026-12-05";
  h.heap_free_b = ESP.getFreeHeap();
  h.uptime_ms = millis();
  h.pin_required = 1;
  h.auth = 0;
  return h;
}

void setTransportClient(int delta) {
  (void)delta;
}
void noteConnDrop() { ++divcore::state().counters.conn_drop; }
uint32_t bootMs() { return g_boot_ms; }

}  // namespace divrt
