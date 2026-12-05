// ble.scan / ble.sniffer — non-blocking BLE services on top of the NimBLE stack the
// vendored firmware already initialised (no second stack). Contract:
// docs/06-div-ui-contract.md §2.4 (radio group), §3.3-3.6, §5.3.1 (ble.scan /
// ble.sniffer rows); design: firmware-div/docs/mvp1-design.md §2-§3.
//
// Upstream reuse (firmware-div/src/bluetooth.cpp — reading only, no TFT drawing):
//   * stack bring-up:   ensureBleStackReady() (utils.h, defined ~42) — releases the
//                       unused Classic-BT RAM then BLEDevice::init() once;
//   * scan object:      BLEDevice::getScan() singleton (BleScan::ensureBleInit ~3500,
//                       BleScan::startBLEScan ~3580); blocking start() is NOT used
//                       here, the console needs its 10 ms tick;
//   * non-blocking:     s_scan->start(0, nullptr, false) + s_scan->stop()
//                       (BluetoothSniffer::startScan/stopScan ~2846-2860);
//   * callbacks:        class AdvCallbacks : public BLEAdvertisedDeviceCallbacks with
//                       portENTER_CRITICAL hand-off to the loop (~2801-2850);
//   * result access:    NimBLEScanResults::getCount()/getDevice() (BleScan ~3620).
#include "div_services.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <stdio.h>
#include <string.h>

#include "div_rt.h"
#include "div_svc.h"
#include "shared.h"
#include "utils.h"

namespace divsvc {
namespace {

constexpr const char* kScanTool = "ble.scan";
constexpr const char* kSniffTool = "ble.sniffer";
constexpr const char* kScanOwner = "ble.scan";
constexpr const char* kSniffOwner = "ble.sniffer";
constexpr uint8_t kMaxRows = 32;      // table rows for ble.scan
constexpr uint8_t kRingSize = 16;     // sniffer ring of lines
constexpr uint32_t kScanWindowMs = 5000;   // one scan pass, then done (upstream: 5 s)
constexpr uint32_t kRetainMs = 30000;      // results stay readable for 30 s
constexpr uint32_t kEventPeriodMs = 200;   // <= 5 Hz (descriptor max_hz 5)
constexpr uint8_t kMaxStored = 48;         // NimBLE result cap for the scan pass

enum Mode : uint8_t { M_IDLE = 0, M_SCAN, M_SNIFF };

BleRow s_rows[kMaxRows];
uint8_t s_n = 0;
Mode s_mode = M_IDLE;
bool s_haveResult = false;      // rows from the last pass are still fresh
bool s_err = false;             // last ble.scan pass failed (state "error")
uint32_t s_cseq = 0;
uint32_t s_startMs = 0;
uint32_t s_resultMs = 0;
bool s_stopReq = false;
NimBLEScan* s_scan = nullptr;

struct SniffEv {
  char mac[18];
  char name[24];
  int8_t rssi;
};
SniffEv s_ring[kRingSize];
volatile uint32_t s_head = 0;      // written by the NimBLE host task
volatile uint32_t s_tail = 0;      // consumed by the main loop
volatile uint32_t s_events = 0;    // captured advertisements
volatile uint32_t s_overflow = 0;  // ring already full: oldest entry replaced
volatile bool s_captureOn = false;
uint32_t s_lastEmitMs = 0;   // main-loop rate limit for rx events
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

// ble.scan descriptor enum: idle|scanning|done|error (tools/tools.json).
const char* scanStateName() {
  if (s_mode == M_SCAN) return "scanning";
  if (s_err) return "error";
  return s_haveResult ? "done" : "idle";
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

// One ASCII line for the log stream: "AA:BB:CC:DD:EE:FF -72 name".
void sniffLine(const SniffEv& ev, char* out, size_t n) {
  char name[24];
  size_t k = 0;
  for (size_t i = 0; ev.name[i] && k + 1 < sizeof name; ++i) {
    const unsigned char c = static_cast<unsigned char>(ev.name[i]);
    name[k++] = (c >= 32 && c <= 126) ? static_cast<char>(c) : '.';
  }
  name[k] = '\0';
  if (name[0])
    snprintf(out, n, "%s %d %s", ev.mac, static_cast<int>(ev.rssi), name);
  else
    snprintf(out, n, "%s %d", ev.mac, static_cast<int>(ev.rssi));
}

void formatMac(const NimBLEAddress& addr, char* out, size_t n) {
  const std::string s = addr.toString();
  clipCopy(out, n, s.c_str(), n ? n - 1 : 0);
  for (char* p = out; *p; ++p) {
    if (*p >= 'a' && *p <= 'f') *p = static_cast<char>(*p - 'a' + 'A');
  }
}

// Runs in the NimBLE host task: copy into the static ring, never touch the TFT,
// the event ring or divrt::emit.
class SniffCb : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice* dev) override {
    if (!dev || !s_captureOn) return;
    char mac[18];
    char name[24];
    formatMac(dev->getAddress(), mac, sizeof mac);
    const std::string n = dev->getName();
    clipCopy(name, sizeof name, n.c_str(), sizeof name - 1);
    const int8_t rssi = static_cast<int8_t>(dev->getRSSI());

    portENTER_CRITICAL(&s_mux);
    if (s_head - s_tail >= kRingSize) {
      ++s_tail;  // keep the newest events, drop the oldest
      ++s_overflow;
    }
    SniffEv& ev = s_ring[s_head % kRingSize];
    memcpy(ev.mac, mac, sizeof ev.mac);
    memcpy(ev.name, name, sizeof ev.name);
    ev.rssi = rssi;
    ++s_head;
    ++s_events;
    portEXIT_CRITICAL(&s_mux);
  }
};

SniffCb s_sniffCb;

bool popEvent(SniffEv* out) {
  bool got = false;
  portENTER_CRITICAL(&s_mux);
  if (s_tail != s_head) {
    *out = s_ring[s_tail % kRingSize];
    ++s_tail;
    got = true;
  }
  portEXIT_CRITICAL(&s_mux);
  return got;
}

// Take ownership of the shared scan object: pause whatever the vendored
// background scanner left running instead of starting a second NimBLE scan.
bool takeScan() {
  if (!ensureBleStackReady()) return false;
  s_scan = NimBLEDevice::getScan();
  if (!s_scan) return false;
  if (s_scan->isScanning()) s_scan->stop();
  s_scan->clearResults();
  return true;
}

void releaseOwner() {
  // Gate the callback before stopping: the NimBLE host task may still be inside
  // onResult while the scan is being torn down.
  s_captureOn = false;
  if (s_scan) {
    s_scan->stop();
    s_scan->setAdvertisedDeviceCallbacks(nullptr, false);
    s_scan->setMaxResults(0xFF);   // library default, restore for legacy features
    s_scan->clearResults();
  }
  if (s_mode == M_SNIFF) divrt::release(kSniffOwner);
  else divrt::release(kScanOwner);
}

void finishScan(bool stopped) {
  const uint32_t ms = millis() - s_startMs;
  s_n = 0;
  if (s_scan) {
    NimBLEScanResults res = s_scan->getResults();
    const int cnt = res.getCount();
    for (int i = 0; i < cnt && s_n < kMaxRows; ++i) {
      NimBLEAdvertisedDevice dev = res.getDevice(static_cast<uint32_t>(i));
      BleRow& r = s_rows[s_n];
      char mac[18];
      formatMac(dev.getAddress(), mac, sizeof mac);
      clipCopy(r.mac, sizeof r.mac, mac, sizeof r.mac - 1);
      const std::string nm = dev.getName();
      if (nm.empty()) clipCopy(r.name, sizeof r.name, "(unknown)", sizeof r.name - 1);
      else clipCopy(r.name, sizeof r.name, nm.c_str(), sizeof r.name - 1);
      r.rssi = static_cast<int16_t>(dev.getRSSI());
      ++s_n;
    }
    // Strongest first (32 rows max, once per pass).
    for (uint8_t i = 1; i < s_n; ++i) {
      BleRow key = s_rows[i];
      int j = static_cast<int>(i) - 1;
      while (j >= 0 && s_rows[j].rssi < key.rssi) {
        s_rows[j + 1] = s_rows[j];
        --j;
      }
      s_rows[j + 1] = key;
    }
  }
  releaseOwner();
  s_mode = M_IDLE;
  s_err = false;
  s_haveResult = true;
  s_resultMs = millis();
  s_stopReq = false;
  char data[24];
  snprintf(data, sizeof data, "{\"devices\":%u}", static_cast<unsigned>(s_n));
  char line[120];
  snprintf(line, sizeof line, "OK scan devices=%u%s", static_cast<unsigned>(s_n),
           stopped ? " stopped" : "");
  divrt::emitDone(kScanTool, "scan", s_cseq, 1, divcore::OK, line, data, ms);
  Serial.printf("[svc] ble.scan done devices=%u ms=%u\n", static_cast<unsigned>(s_n),
                static_cast<unsigned>(ms));
}

void finishScanErr(uint16_t code, const char* why, uint32_t ms) {
  releaseOwner();
  s_mode = M_IDLE;
  s_err = true;
  s_haveResult = false;
  s_n = 0;
  s_stopReq = false;
  char line[120];
  snprintf(line, sizeof line, "ERR scan %s", why ? why : "failed");
  divrt::emitDone(kScanTool, "scan", s_cseq, 0, code, line, "{\"devices\":0}", ms);
  Serial.printf("[svc] ble.scan err code=%u %s\n", static_cast<unsigned>(code),
                why ? why : "");
}

void finishSniff(uint16_t code, const char* why) {
  const uint32_t ms = millis() - s_startMs;
  const uint32_t events = s_events;
  releaseOwner();
  s_mode = M_IDLE;
  s_stopReq = false;
  divrt::setTool(kSniffTool, "idle");
  char data[32];
  snprintf(data, sizeof data, "{\"events\":%lu}", static_cast<unsigned long>(events));
  char line[120];
  if (code == divcore::OK)
    snprintf(line, sizeof line, "OK sniff events=%lu", static_cast<unsigned long>(events));
  else
    snprintf(line, sizeof line, "ERR sniff %s events=%lu", why ? why : "failed",
             static_cast<unsigned long>(events));
  divrt::emitDone(kSniffTool, "sniff", s_cseq, code == divcore::OK ? 1 : 0, code, line, data,
                  ms);
  Serial.printf("[svc] ble.sniffer %s events=%lu ms=%u\n", code == divcore::OK ? "done" : "err",
                static_cast<unsigned long>(events), static_cast<unsigned>(ms));
}

uint16_t startScan(const divcore::CmdIn& cmd, const char** busyGroup) {
  if (s_mode != M_IDLE) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  if (!divrt::acquire(divrt::GRP_RADIO, kScanOwner)) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  s_cseq = cmd.cseq;
  s_startMs = millis();
  s_stopReq = false;
  s_captureOn = false;
  s_err = false;
  s_mode = M_SCAN;
  if (!takeScan()) {
    finishScanErr(divcore::HW_FAULT, "ble stack", millis() - s_startMs);
    return divcore::HW_FAULT;
  }
  s_scan->setActiveScan(true);
  s_scan->setMaxResults(kMaxStored);
  const uint32_t ms = millis() - s_startMs;
  if (!s_scan->start(0, nullptr, false)) {   // non-blocking, continuous
    finishScanErr(divcore::HW_FAULT, "scan start", ms);
    return divcore::HW_FAULT;
  }
  divrt::setTool(kScanTool, "scanning");
  Serial.printf("[svc] ble.scan start heap=%u\n", static_cast<unsigned>(ESP.getFreeHeap()));
  return divcore::OK;
}

uint16_t startSniff(const divcore::CmdIn& cmd, const char** busyGroup) {
  if (s_mode != M_IDLE) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  if (!divrt::acquire(divrt::GRP_RADIO, kSniffOwner)) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  s_cseq = cmd.cseq;
  s_startMs = millis();
  s_stopReq = false;
  s_err = false;
  s_mode = M_SNIFF;
  if (!takeScan()) {
    finishSniff(divcore::HW_FAULT, "ble stack");
    return divcore::HW_FAULT;
  }
  // Fresh ring for this run.
  portENTER_CRITICAL(&s_mux);
  s_head = 0;
  s_tail = 0;
  s_events = 0;
  s_overflow = 0;
  portEXIT_CRITICAL(&s_mux);
  s_captureOn = true;
  s_scan->setActiveScan(false);       // passive: never emit scan requests
  s_scan->setMaxResults(0);           // callbacks only, no NimBLE-side storage
  s_scan->setAdvertisedDeviceCallbacks(&s_sniffCb, true);
  if (!s_scan->start(0, nullptr, false)) {
    finishSniff(divcore::HW_FAULT, "scan start");
    return divcore::HW_FAULT;
  }
  divrt::setTool(kSniffTool, "running");
  Serial.printf("[svc] ble.sniffer start heap=%u\n", static_cast<unsigned>(ESP.getFreeHeap()));
  return divcore::OK;
}

bool owns_(const char* tool) { return tool && strncmp(tool, "ble.", 4) == 0; }

void begin_() {}

void tick_(uint32_t now) {
  if (s_mode == M_SCAN) {
    if (feature_active) {          // a legacy TFT feature took the radio
      finishScanErr(divcore::BUSY, "aborted legacy", now - s_startMs);
      return;
    }
    if (s_stopReq || (now - s_startMs) >= kScanWindowMs) finishScan(s_stopReq);
    return;
  }
  if (s_mode == M_SNIFF) {
    if (feature_active) {
      finishSniff(divcore::BUSY, "aborted legacy");
      return;
    }
    if (s_stopReq) {
      finishSniff(divcore::OK, nullptr);
      return;
    }
    // Emit at most one line per 200 ms; the ring keeps the newest events.
    if (now - s_lastEmitMs < kEventPeriodMs) return;
    SniffEv ev;
    bool any = false;
    while (popEvent(&ev)) any = true;
    if (!any) return;
    s_lastEmitMs = now;
    char line[120];
    sniffLine(ev, line, sizeof line);
    char data[24];
    snprintf(data, sizeof data, "{\"events\":%lu}",
             static_cast<unsigned long>(s_events));
    divrt::emit("rx", kSniffTool, "sniff", s_cseq, 1, divcore::OK, line, data, 0);
    return;
  }
  // Idle: age out the finished scan table so a stale list is not shown forever.
  if (s_haveResult && (now - s_resultMs) >= kRetainMs) {
    s_haveResult = false;
    s_n = 0;
  }
}

uint16_t dispatch_(const divcore::CmdIn& cmd, char* why, size_t whyN,
                   const char** busyGroup) {
  const bool isSniffTool = strcmp(cmd.tool, kSniffTool) == 0;
  if (!isSniffTool && strcmp(cmd.tool, kScanTool) != 0) {
    // 37 tools are still LEGACY-served: they have no command surface yet.
    if (why && whyN) snprintf(why, whyN, "legacy");
    return divcore::UNSUPPORTED;
  }
  if (strcmp(cmd.action, "stop") == 0) {
    // Idempotent for both tools: always OK.
    if (s_mode != M_IDLE) s_stopReq = true;   // finished in tick_()
    else {
      const char* o = divrt::owner();
      if (o && o[0] && (strcmp(o, kScanOwner) == 0 || strcmp(o, kSniffOwner) == 0))
        divrt::release(o);
      const char* mine = isSniffTool ? kSniffTool : kScanTool;
      // Never stomp another tool's header: only clear the state we own.
      if (strcmp(divcore::state().tool.id, mine) == 0) divrt::setTool(mine, "idle");
    }
    return divcore::OK;
  }
  if (isSniffTool) {
    if (strcmp(cmd.action, "sniff") == 0) return startSniff(cmd, busyGroup);
  } else {
    if (strcmp(cmd.action, "scan") == 0) return startScan(cmd, busyGroup);
  }
  if (why && whyN) snprintf(why, whyN, "action");
  return divcore::UNSUPPORTED;
}

size_t status_(const char* tool, char* out, size_t n) {
  if (!out || n == 0) return 0;
  int len;
  if (tool && strcmp(tool, kSniffTool) == 0) {
    len = snprintf(out, n, "{\"state\":\"%s\",\"events\":%lu,\"drop\":%lu}",
                   s_mode == M_SNIFF ? "running" : "idle",
                   static_cast<unsigned long>(s_events),
                   static_cast<unsigned long>(s_overflow));
  } else if (tool && strcmp(tool, kScanTool) == 0) {
    len = snprintf(out, n, "{\"state\":\"%s\",\"devices\":%u}", scanStateName(),
                   static_cast<unsigned>(s_n));
  } else {
    len = snprintf(out, n, "{\"state\":\"idle\"}");   // other ble.* stay LEGACY
  }
  return len < 0 ? 0 : static_cast<size_t>(len);
}

}  // namespace

const Service kBleService = {"ble", owns_, begin_, tick_, dispatch_, status_};

int bleRows() { return s_n; }

const BleRow* bleRow(int i) {
  if (i < 0 || i >= static_cast<int>(s_n)) return nullptr;
  return &s_rows[i];
}

}  // namespace divsvc
