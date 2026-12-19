// DIV BLE control channel (R6). RF-Lab GATT transport for the DIV JSON envelopes;
// see div_ble.h and docs/06-div-ui-contract.md §3.11.
//
// Threading: PWM/NimBLE callbacks only copy a completed line into one pending
// slot; parsing, dispatch and notifications run from divrt::tick() on the main
// loop, so services never run concurrently with the shell.
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <atomic>
#include "nimble/porting/nimble/include/os/os_mbuf.h"
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "div_ble.h"
#include "div_core.h"
#include "div_rt.h"
#include "div_services.h"
#include "div_tx_queue.h"

extern bool feature_active;  // Touchscreen.cpp: legacy while() feature running

namespace {

// RF-Lab BLE transport: same NUS-style service as the C3 firmware so the Android
// and Watch clients use one GATT stack. Payload stays DIV JSON (hello.target=div).
constexpr char kSvcUuid[] = "5a3d0001-7c1f-4b8e-9a55-52464c414231";
constexpr char kRxUuid[] = "5a3d0002-7c1f-4b8e-9a55-52464c414231";
constexpr char kTxUuid[] = "5a3d0003-7c1f-4b8e-9a55-52464c414231";
constexpr char kDevName[] = "RF-Lab-DIV";
constexpr char kPin[] = "1234";
constexpr size_t kInMax = 512;      // contract limits.line_max
constexpr uint32_t kStatePeriodMs = 1000;  // <= 5 Hz per contract
constexpr uint16_t kDefMtu = 23;

NimBLEServer* s_srv = nullptr;
NimBLECharacteristic* s_tx = nullptr;
NimBLECharacteristic* s_rx = nullptr;
std::atomic<bool> s_conn{false};
std::atomic<bool> s_newConnection{false};
bool s_helloNeeded = false;
volatile uint16_t s_mtu = kDefMtu;
volatile uint16_t s_handle = 0;
bool s_ready = false;
bool s_auth = false;
uint8_t s_wrong = 0;
uint32_t s_since = 0;
uint32_t s_lastState = 0;
uint32_t s_lastAdv = 0;
bool s_advOverride = false;

char s_in[kInMax + 1];
size_t s_inLen = 0;
char s_pending[kInMax + 1];
volatile bool s_pendingReady = false;

// Output staging: 2 KB covers one state envelope (~650 B), a tool descriptor
// (contract <= 900 B) or an event line; one line is produced at a time.
char s_out[2048];

// TX queue: completed lines are queued here and drained from tick(), never sent
// from a service call. Back-to-back notify() calls exhaust the NimBLE msys pool
// and the failed notifications are dropped silently (notify() returns void in
// NimBLE-Arduino 1.4.2), which corrupted tools pages on a real phone
// (2026-12-13: a 12-tool page arrived as 7 lines + 1 corrupted line, and the
// page header was lost). Queueing decouples production from the controller's TX
// budget and lets the msys free count act as the pacing signal.
constexpr size_t kTxChunkMax = 244;
constexpr int kTxBurst = 4;       // chunks per tick; the msys gate paces the rest
constexpr int kMsysMinFree = 2;   // keep headroom for the host's own traffic

divble::TxQueue s_queue;
uint32_t s_txDrop = 0;
uint16_t s_itvlMs = 12;

void notifyRaw(const void* p, size_t n) {
  if (!s_tx || !s_conn || s_newConnection || n == 0) return;
  if (s_tx->getSubscribedCount() == 0) return;  // nobody is listening
  s_tx->notify(static_cast<const uint8_t*>(p), n, true);
}

size_t txChunk() {
  size_t chunk = (s_mtu > 3) ? static_cast<size_t>(s_mtu) - 3 : 20;
  if (chunk > kTxChunkMax) chunk = kTxChunkMax;
  return chunk;
}

// Queue one complete line (the '\n' terminator is added here). A full queue
// drops the new line and counts it, so a stuck client cannot stall the firmware.
bool sendLine(const char* s, size_t n) {
  if (!n) return false;
  if (s_queue.pushLine(s, n)) return true;
  ++s_txDrop;
  return false;
}

// Push as much of the queue as the controller can take right now: stop when the
// msys pool runs low (the gate) or after kTxBurst chunks (keeps tick() bounded).
void drainTx() {
  if (!s_conn || !s_tx || s_tx->getSubscribedCount() == 0) return;
  const size_t chunk = txChunk();
  int burst = 0;
  char tmp[kTxChunkMax];
  while (s_queue.size() && burst < kTxBurst) {
    if (os_msys_num_free() < kMsysMinFree) break;
    const size_t n = s_queue.pop(tmp, chunk);
    notifyRaw(tmp, n);
    ++burst;
  }
}

bool sendJson(divcore::Json& j) {
  j.size();
  return j.ok && sendLine(j.buf, j.len);
}

size_t helloLine(char* out, size_t cap) {
  const divcore::HelloInfo h = divrt::hello();
  divcore::Json j(out, cap);
  j.raw("{\"t\":\"hello\",\"v\":1,\"seq\":");
  j.unum(divcore::nextSeq());
  j.raw(",\"fw\":"); j.str(h.fw);
  j.raw(",\"build\":"); j.str(h.build);
  j.raw(",\"ui\":"); j.str(h.ui);
  j.raw(",\"proto\":1,\"target\":"); j.str(h.target);
  j.raw(",\"board\":"); j.str(h.board);
  j.raw(",\"tools_meta\":{\"n\":");
  j.unum(static_cast<unsigned long long>(divcore::toolCount()));
  j.raw(",\"ver\":1,\"hash\":\"v1\"}");
  j.raw(",\"pin_required\":1,\"auth\":0}");
  j.size();
  return j.ok ? j.len : 0;
}

void sendAuth(uint8_t ok, uint16_t code) {
  divcore::Json j(s_out, sizeof s_out);
  j.raw("{\"t\":\"auth\",\"v\":1,\"seq\":");
  j.unum(divcore::nextSeq());
  j.raw(",\"ok\":"); j.unum(ok);
  j.raw(",\"code\":"); j.unum(code);
  j.raw(",\"target\":\"div\"}");
  sendJson(j);
}

void sendErr(uint16_t code, const char* line) {
  divcore::Json j(s_out, sizeof s_out);
  j.raw("{\"t\":\"err\",\"v\":1,\"seq\":");
  j.unum(divcore::nextSeq());
  j.raw(",\"code\":"); j.unum(code);
  j.raw(",\"line\":"); j.str(line ? line : "");
  j.ch('}');
  sendJson(j);
}

bool queueTools(uint32_t cseq, uint32_t page, uint32_t pageSize) {
  if (pageSize < 1) pageSize = 8;
  if (pageSize > 12) pageSize = 12;
  const int total = divcore::toolCount();
  const uint32_t pages = (total + pageSize - 1) / pageSize;
  {
    divcore::Json j(s_out, sizeof s_out);
    j.raw("{\"t\":\"tools\",\"v\":1,\"seq\":");
    j.unum(divcore::nextSeq());
    j.raw(",\"cseq\":"); j.unum(cseq);
    j.raw(",\"page\":"); j.unum(page);
    j.raw(",\"pages\":"); j.unum(pages);
    j.raw(",\"n\":"); j.unum(static_cast<unsigned long long>(total));
    j.ch('}');
    if (!sendJson(j)) return false;
  }
  const uint32_t start = page * pageSize;
  for (uint32_t i = start; i < start + pageSize && i < static_cast<uint32_t>(total); ++i) {
    divcore::Json j(s_out, sizeof s_out);
    j.raw("{\"t\":\"tool\",\"v\":1,\"seq\":");
    j.unum(divcore::nextSeq());
    j.raw(",\"cseq\":"); j.unum(cseq);
    j.raw(",\"item\":");
    const size_t n = divcore::toolJsonAt(j, static_cast<int>(i), divrt::caps(), 1);
    if (!j.ok || n == 0) return false;
    j.ch('}');
    if (!sendJson(j)) return false;
  }
  return true;
}

// Extract `"<key>":"<value>"` into out. The get-query lines are flat, so a
// substr scan keeps this dependency-free (no JSON parser on the hot path).
bool jsonString(const char* line, const char* key, char* out, size_t n) {
  char pat[24];
  snprintf(pat, sizeof pat, "\"%s\"", key);
  const char* p = strstr(line, pat);
  if (!p) return false;
  p = strchr(p + strlen(pat), ':');
  if (!p) return false;
  ++p;
  while (*p == ' ') ++p;
  if (*p != '"') return false;
  ++p;
  const char* e = strchr(p, '"');
  if (!e) return false;
  size_t len = static_cast<size_t>(e - p);
  if (n) {
    if (len > n - 1) len = n - 1;
    memcpy(out, p, len);
    out[len] = '\0';
  }
  return true;
}

// `get what=rows`: table snapshot for a tool that declares stream.k=="table".
void sendRows(uint32_t cseq, const char* tool, uint32_t page, uint32_t pageSize) {
  const divcore::ToolDef* td = divcore::findTool(tool);
  if (!td || !td->stream || strcmp(td->stream->k, "table") != 0) {
    sendErr(divcore::BAD_PARAM, "no table");
    return;
  }
  if (pageSize < 1) pageSize = 8;
  if (pageSize > 8) pageSize = 8;  // one line must stay small on MTU 23 links
  uint32_t total = 0;
  divsvc::rowsJson(tool, 0, 0, nullptr, &total);  // count only (n/pages first)
  const uint32_t pages = (total + pageSize - 1) / pageSize;
  divcore::Json j(s_out, sizeof s_out);
  j.raw("{\"t\":\"rows\",\"v\":1,\"seq\":"); j.unum(divcore::nextSeq());
  j.raw(",\"cseq\":"); j.unum(cseq);
  j.raw(",\"tool\":"); j.str(tool);
  j.raw(",\"n\":"); j.unum(total);
  j.raw(",\"page\":"); j.unum(page);
  j.raw(",\"pages\":"); j.unum(pages);
  j.raw(",\"cols\":[");
  for (uint8_t i = 0; i < td->stream->nfields; ++i) {
    if (i) j.ch(',');
    j.str(td->stream->fields[i].k);
  }
  j.raw("],\"rows\":");
  divsvc::rowsJson(tool, page, pageSize, &j, &total);
  j.ch('}');
  sendJson(j);
}

bool pinMatches(const char* line) {
  const char* p = strstr(line, "\"pin\"");
  if (!p) return false;
  p = strchr(p, ':');
  if (!p) return false;
  ++p;
  while (*p == ' ') ++p;
  if (*p != '"') return false;
  ++p;
  const size_t n = strlen(kPin);
  return strncmp(p, kPin, n) == 0 && p[n] == '"';
}

void handleLine(char* line) {
  // trim CR/LF/spaces
  while (*line == ' ') ++line;
  size_t n = strlen(line);
  while (n && (line[n - 1] == '\r' || line[n - 1] == '\n' || line[n - 1] == ' ')) line[--n] = '\0';
  if (!n) return;

  if (!s_auth) {
    if (strcmp(line, kPin) == 0) {
      s_auth = true;
      s_wrong = 0;
      sendAuth(1, divcore::OK);
      return;
    }
    if (strstr(line, "\"t\":\"auth\"") || strstr(line, "\"t\": \"auth\"")) {
      if (pinMatches(line)) {
        s_auth = true;
        s_wrong = 0;
        sendAuth(1, divcore::OK);
      } else {
        ++s_wrong;
        sendAuth(0, divcore::PIN_WRONG);
        if (s_wrong >= 5 && s_srv) s_srv->disconnect(s_handle);
      }
      return;
    }
    sendErr(divcore::AUTH_REQUIRED, "auth first");
    return;
  }

  if (strstr(line, "\"t\":\"get\"") || strstr(line, "\"t\": \"get\"")) {
    uint32_t cseq = 0, page = 0, pageSize = 8;
    const char* c = strstr(line, "\"cseq\"");
    if (c) cseq = static_cast<uint32_t>(strtoul(strchr(c, ':') + 1, nullptr, 10));
    const char* p = strstr(line, "\"page\"");
    if (p && strchr(p, ':')) page = static_cast<uint32_t>(strtoul(strchr(p, ':') + 1, nullptr, 10));
    const char* s = strstr(line, "\"page_size\"");
    if (s) pageSize = static_cast<uint32_t>(strtoul(strchr(s, ':') + 1, nullptr, 10));
    if (strstr(line, "\"rows\"")) {
      char tool[48] = {0};
      if (!jsonString(line, "tool", tool, sizeof tool)) {
        sendErr(divcore::BAD_PARAM, "rows: no tool");
        return;
      }
      sendRows(cseq, tool, page, pageSize);
      return;
    }
    if (strstr(line, "\"tools\"")) {
      const size_t before = s_queue.size();
      if (!queueTools(cseq, page, pageSize)) {
        s_queue.rollback(before);
        sendErr(divcore::QUEUE_FULL, "tools: queue full");
      }
    } else {
      sendErr(divcore::BAD_PARAM, "unknown what");
    }
    return;
  }

  char why[64];
  why[0] = '\0';
  divcore::CmdIn& cmd = divcore::commandScratch();
  uint16_t code = divcore::parseCmd(line, &cmd, why, sizeof why);
  const char* what = "";
  if (code == divcore::OK)
    code = divcore::validateCmd(cmd, divrt::caps(), &what, why, sizeof why);
  const char* busyGroup = "";
  if (code == divcore::OK) {
    const char* owner = divrt::owner();
    if (owner && strcmp(owner, "legacy") == 0) {
      code = divcore::BUSY;
      busyGroup = "legacy";
      snprintf(why, sizeof why, "legacy");
    }
  }
  if (code == divcore::OK) code = divsvc::dispatch(cmd, why, sizeof why, &busyGroup);
  if (code != divcore::OK) ++divcore::state().counters.cmd_reject;

  const divcore::ToolDef* td = divcore::findTool(cmd.tool);
  const divcore::ActionDef* ad = td ? divcore::findAction(*td, cmd.action) : nullptr;
  const int accepted = (!(ad && ad->stop) && code == divcore::OK) ? 1 : 0;
  divcore::Json j(s_out, sizeof s_out);
  divcore::ackJson(j, cmd, code, accepted, busyGroup, 0, why);
  sendJson(j);
}

void sendEvents(uint32_t now) {
  (void)now;
  const uint32_t latest = divcore::eventsCursor();
  if (latest == s_since) return;
  const int n = divcore::eventsCount();
  bool tooOld = false;
  if (s_since && n == 32) {
    const divcore::Event* first = divcore::eventsAt(0);
    if (first && first->seq > s_since + 1) tooOld = true;
  }
  for (int i = 0; i < n; ++i) {
    const divcore::Event* ev = divcore::eventsAt(i);
    if (!ev || (s_since && ev->seq <= s_since)) continue;
    divcore::Json j(s_out, sizeof s_out);
    if (divcore::eventJson(j, *ev) == 0 || !j.ok) continue;
    sendJson(j);
  }
  s_since = latest;
  if (tooOld) s_lastState = 0;  // force a fresh snapshot after a gap
}

class ServerCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* srv, ble_gap_conn_desc* desc) override {
    s_handle = desc->conn_handle;
    s_mtu = srv->getPeerMTU(desc->conn_handle);
    s_itvlMs = desc->conn_itvl ? static_cast<uint16_t>(desc->conn_itvl * 5 / 4) : 12;
    s_auth = false;
    s_wrong = 0;
    s_inLen = 0;
    s_pendingReady = false;
    s_since = divcore::lastSeq();
    s_lastState = 0;
    s_newConnection = true;
    s_conn = true;
    divrt::setTransportClient(1);
    Serial.printf("[ble] console connected mtu=%u itvl=%ums msys=%d/%d heap=%u\n",
                  (unsigned)s_mtu, (unsigned)s_itvlMs, os_msys_num_free(),
                  os_msys_count(), (unsigned)ESP.getFreeHeap());
  }
  void onDisconnect(NimBLEServer*) override {
    s_conn = false;
    s_auth = false;
    s_inLen = 0;
    s_pendingReady = false;
    divrt::setTransportClient(-1);
    Serial.println("[ble] console disconnected");
    if (s_ready) NimBLEDevice::startAdvertising();
  }
  void onMTUChange(uint16_t mtu, ble_gap_conn_desc* desc) override {
    s_mtu = mtu;
    if (desc && desc->conn_itvl) {
      s_itvlMs = static_cast<uint16_t>(desc->conn_itvl * 5 / 4);
    }
    Serial.printf("[ble] console mtu=%u itvl=%ums\n", (unsigned)mtu,
                  (unsigned)s_itvlMs);
  }
};

class RxCb : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c) override {
    std::string v = c->getValue();
    for (char ch : v) {
      if (ch == '\n' || ch == '\r') {
        if (s_inLen) {
          if (!s_pendingReady) {
            memcpy(s_pending, s_in, s_inLen);
            s_pending[s_inLen] = '\0';
            s_pendingReady = true;
          }
          s_inLen = 0;
        }
        continue;
      }
      if (s_inLen + 1 >= sizeof s_in) {
        s_inLen = 0;  // drop oversized line; the client will retry
        continue;
      }
      s_in[s_inLen++] = ch;
    }
    // Accept clients that write a complete command without a trailing newline
    // ("1234" for PIN, or a JSON object ending in '}').
    if (!s_pendingReady && s_inLen &&
        (s_in[s_inLen - 1] == '}' || strcmp(s_in, "1234") == 0)) {
      memcpy(s_pending, s_in, s_inLen);
      s_pending[s_inLen] = '\0';
      s_pendingReady = true;
      s_inLen = 0;
    }
  }
};

}  // namespace

namespace divble {

void begin() {
  if (s_ready) return;
  const uint32_t heap = ESP.getFreeHeap();
  if (heap < 20000) {
    Serial.printf("[ble] console skipped (low heap) heap=%u\n", (unsigned)heap);
    return;
  }
  s_srv = NimBLEDevice::createServer();
  if (!s_srv) return;
  s_srv->setCallbacks(new ServerCb());
  NimBLEService* svc = s_srv->createService(kSvcUuid);
  if (!svc) return;
  s_rx = svc->createCharacteristic(kRxUuid, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  s_tx = svc->createCharacteristic(kTxUuid, NIMBLE_PROPERTY::NOTIFY);
  if (!s_rx || !s_tx) return;
  s_rx->setCallbacks(new RxCb());
  svc->start();
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (adv) {
    adv->setName(kDevName);
    adv->addServiceUUID(kSvcUuid);
    adv->setScanResponse(true);
    adv->start();
  }
  s_ready = true;
  Serial.printf("[ble] console service up, name=%s heap=%u\n", kDevName,
                (unsigned)ESP.getFreeHeap());
}

void tick() {
  if (!s_ready) return;
  const uint32_t now = millis();
  // Only the loop may touch/free the queue. A reconnect between ticks must
  // discard the old session even when the loop never observed a disconnect.
  if (!s_conn) {
    if (s_queue.size()) s_queue.clear();
  } else if (s_newConnection.exchange(false)) {
    s_queue.clear();
    s_helloNeeded = true;
  }
  if (s_helloNeeded && s_conn && s_tx && s_tx->getSubscribedCount() > 0) {
    // Wait for the client's TX subscription: a notify before CCCD is enabled
    // is silently discarded (measured 2026-12-06 with the C3 probe).
    s_helloNeeded = false;
    char hello[640];
    const size_t n = helloLine(hello, sizeof hello);
    if (n) sendLine(hello, n);
  }
  if (s_pendingReady && s_conn) {
    s_pendingReady = false;
    handleLine(s_pending);
  }
  if (s_conn && s_auth) {
    sendEvents(now);
    if (now - s_lastState >= kStatePeriodMs) {
      s_lastState = now;
      divcore::Json j(s_out, sizeof s_out);
      divcore::stateJson(j, divcore::state());
      sendJson(j);
    }
  }
  drainTx();
  // Advertising shares the 2.4 GHz radio with BLE/WiFi scan features. While a
  // service holds GRP_RADIO (wifi.scan, ble.scan, ...) or a legacy while()
  // feature runs, pause advertising so scans keep their dwell budget; resume
  // when the radio is free again. There is no WiFi uplink any more.
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  const bool radioBusy = (divrt::heldGroups() & divrt::GRP_RADIO) != 0 || feature_active;
  if (!s_advOverride && !s_conn && adv) {
    if (radioBusy) {
      if (adv->isAdvertising()) adv->stop();
    } else if (now - s_lastAdv > 2000) {
      s_lastAdv = now;
      if (!adv->isAdvertising()) adv->start();
    }
  }
}

bool connected() { return s_conn; }
uint16_t mtu() { return s_mtu; }
uint32_t txQueued() { return static_cast<uint32_t>(s_queue.size()); }
uint32_t txDropped() { return s_txDrop; }
uint16_t connIntervalMs() { return s_itvlMs; }
bool advertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  return adv && adv->isAdvertising();
}

void setAdvertiseOverride(bool on) {
  s_advOverride = on;
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (on && adv && !s_conn && adv->isAdvertising()) adv->stop();
}

void restoreAdvertising() {
  s_advOverride = false;
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (!adv) return;
  adv->stop();
  adv->removeServices();
  adv->reset();
  adv->setName(kDevName);
  adv->addServiceUUID(kSvcUuid);
  adv->setScanResponse(true);
  if (!s_conn) adv->start();
  s_lastAdv = millis();
}

}  // namespace divble
