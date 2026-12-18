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
#include "div_ble.h"
#include "div_svc.h"
#include "shared.h"
#include "utils.h"

// Bridges into the vendored upstream bluetooth.cpp features (same translation
// unit's payload builders / detectors; no TFT state is touched by these calls).
namespace BleSpoofer {
extern int deviceType;
void setAdvertisingData();
NimBLEAdvertisementData getAdvertismentData();
}  // namespace BleSpoofer
namespace SourApple {
NimBLEAdvertisementData getOAdvertisementData();
}  // namespace SourApple
namespace AirTagSpoofer {
void buildPayloadForService(int modelIndex, uint8_t* outPacket, uint8_t* outMac);
}  // namespace AirTagSpoofer
namespace AirTagSniffer {
bool parseAppleAdvForService(
    const uint8_t* data,
    size_t len,
    uint8_t* kindOut,
    uint8_t* statusOut);
}  // namespace AirTagSniffer
namespace BleSkimmer {
bool matchSignatureForService(
    const char* name,
    char* labelOut,
    size_t labelSz,
    uint8_t* threatOut);
void extractNameForService(NimBLEAdvertisedDevice* device, char* out, size_t outSz);
}  // namespace BleSkimmer

namespace divsvc {
namespace {

constexpr const char* kScanTool = "ble.scan";
constexpr const char* kSniffTool = "ble.sniffer";
constexpr const char* kAirtagTool = "ble.airtag_sniff";
constexpr const char* kSkimmerTool = "ble.skimmer";
constexpr const char* kSpooferTool = "ble.spoofer";
constexpr const char* kSourTool = "ble.sour_apple";
constexpr const char* kAirSpoofTool = "ble.airtag_spoof";
constexpr const char* kScanOwner = "ble.scan";
constexpr const char* kSniffOwner = "ble.sniffer";
constexpr const char* kAirtagOwner = "ble.airtag_sniff";
constexpr const char* kSkimmerOwner = "ble.skimmer";
constexpr const char* kSpooferOwner = "ble.spoofer";
constexpr const char* kSourOwner = "ble.sour_apple";
constexpr const char* kAirSpoofOwner = "ble.airtag_spoof";
constexpr uint8_t kMaxRows = 32;      // table rows for ble.scan
constexpr uint8_t kRingSize = 16;     // sniffer ring of lines
constexpr uint32_t kScanWindowMs = 5000;   // one scan pass, then done (upstream: 5 s)
constexpr uint32_t kRetainMs = 30000;      // results stay readable for 30 s
constexpr uint32_t kEventPeriodMs = 200;   // <= 5 Hz (descriptor max_hz 5)
constexpr uint8_t kMaxStored = 48;         // NimBLE result cap for the scan pass
constexpr uint32_t kAdvMaxMs = 60000;      // advertising tools self-limit
constexpr uint32_t kSourAdvMs = 100;       // upstream Sour Apple re-bursts ~40 ms
constexpr uint32_t kAirAdvMs = 120;        // upstream AirTag burst interval
constexpr const char* kAdvUuid = "00003082-0000-1000-9000-00805f9b34fb";

enum Mode : uint8_t { M_IDLE = 0, M_SCAN, M_SNIFF, M_AIRTAG, M_SKIMMER, M_ADV };
enum AdvKind : uint8_t { ADV_SPOOFER = 0, ADV_SOUR, ADV_AIRTAG };

BleRow s_rows[kMaxRows];
uint8_t s_n = 0;
Mode s_mode = M_IDLE;
AdvKind s_advKind = ADV_SPOOFER;
const char* s_advTool = "";
int s_advDevice = 1;
int s_advModel = 0;
uint32_t s_advStartMs = 0;
uint32_t s_advLastBurstMs = 0;
uint32_t s_advLastEventMs = 0;
uint32_t s_advTx = 0;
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
volatile uint8_t s_cbKind = 0;     // 1=sniffer, 2=airtag, 3=skimmer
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

void pushEv(const char* mac, const char* name, int8_t rssi) {
  portENTER_CRITICAL(&s_mux);
  if (s_head - s_tail >= kRingSize) {
    ++s_tail;  // keep the newest events, drop the oldest
    ++s_overflow;
  }
  SniffEv& ev = s_ring[s_head % kRingSize];
  clipCopy(ev.mac, sizeof ev.mac, mac, sizeof ev.mac - 1);
  clipCopy(ev.name, sizeof ev.name, name, sizeof ev.name - 1);
  ev.rssi = rssi;
  ++s_head;
  ++s_events;
  portEXIT_CRITICAL(&s_mux);
}

// Runs in the NimBLE host task: copy into the static ring, never touch the TFT,
// the event ring or divrt::emit. Detection logic is delegated to the vendored
// upstream namespaces (AirTagSniffer/BleSkimmer) through their bridge functions.
class SniffCb : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice* dev) override {
    if (!dev || !s_captureOn) return;
    char mac[18];
    formatMac(dev->getAddress(), mac, sizeof mac);
    const uint8_t kind = s_cbKind;
    const int8_t rssi = static_cast<int8_t>(dev->getRSSI());
    if (kind == 2) {  // ble.airtag_sniff
      if (!dev->haveManufacturerData()) return;
      const std::string md = dev->getManufacturerData();
      uint8_t appleKind = 0;
      uint8_t status = 0;
      if (!AirTagSniffer::parseAppleAdvForService(
              reinterpret_cast<const uint8_t*>(md.data()), md.size(), &appleKind,
              &status)) {
        return;
      }
      pushEv(mac, appleKind == 0 ? "FindMy" : "NewAT", rssi);
      return;
    }
    if (kind == 3) {  // ble.skimmer
      char rawName[32];
      BleSkimmer::extractNameForService(dev, rawName, sizeof rawName);
      char label[12];
      uint8_t threat = 0;
      if (!BleSkimmer::matchSignatureForService(rawName, label, sizeof label, &threat)) {
        return;
      }
      pushEv(mac, rawName[0] ? rawName : label, rssi);
      return;
    }
    char name[24];
    const std::string n = dev->getName();
    clipCopy(name, sizeof name, n.c_str(), sizeof name - 1);
    pushEv(mac, name, rssi);
  }
};

SniffCb s_sniffCb;

const divcore::ParamVal* findParam(const divcore::CmdIn& c, const char* k) {
  for (int i = 0; i < c.nparams; ++i)
    if (strcmp(c.params[i].k, k) == 0) return &c.params[i];
  return nullptr;
}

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

const char* ownerForMode() {
  switch (s_mode) {
    case M_SNIFF: return kSniffOwner;
    case M_AIRTAG: return kAirtagOwner;
    case M_SKIMMER: return kSkimmerOwner;
    case M_ADV: return s_advTool;
    default: return kScanOwner;
  }
}

const char* toolForMode() {
  switch (s_mode) {
    case M_SNIFF: return kSniffTool;
    case M_AIRTAG: return kAirtagTool;
    case M_SKIMMER: return kSkimmerTool;
    case M_ADV: return s_advTool;
    default: return kScanTool;
  }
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
  s_cbKind = 0;
  const char* o = ownerForMode();
  if (o && o[0]) divrt::release(o);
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

void upsertPassiveRow(const SniffEv& ev) {
  for (uint8_t i = 0; i < s_n; ++i) {
    if (strcmp(s_rows[i].mac, ev.mac) == 0) {
      clipCopy(s_rows[i].name, sizeof s_rows[i].name, ev.name, sizeof s_rows[i].name - 1);
      s_rows[i].rssi = ev.rssi;
      return;
    }
  }
  if (s_n < kMaxRows) {
    BleRow& r = s_rows[s_n++];
    clipCopy(r.name, sizeof r.name, ev.name, sizeof r.name - 1);
    clipCopy(r.mac, sizeof r.mac, ev.mac, sizeof r.mac - 1);
    r.rssi = ev.rssi;
    return;
  }
  int weakest = 0;
  for (uint8_t i = 1; i < s_n; ++i)
    if (s_rows[i].rssi < s_rows[weakest].rssi) weakest = i;
  if (ev.rssi <= s_rows[weakest].rssi) return;
  clipCopy(s_rows[weakest].name, sizeof s_rows[weakest].name, ev.name,
           sizeof s_rows[weakest].name - 1);
  clipCopy(s_rows[weakest].mac, sizeof s_rows[weakest].mac, ev.mac,
           sizeof s_rows[weakest].mac - 1);
  s_rows[weakest].rssi = ev.rssi;
}

void finishPassive(uint16_t code, const char* why) {
  const uint32_t ms = millis() - s_startMs;
  const char* tool = toolForMode();
  const uint8_t hits = s_n;
  const uint32_t events = s_events;
  releaseOwner();
  s_mode = M_IDLE;
  s_stopReq = false;
  s_err = (code != divcore::OK);
  s_haveResult = hits > 0;
  s_resultMs = millis();
  char line[120];
  char data[64];
  if (code == divcore::OK) {
    snprintf(line, sizeof line, "OK %s hits=%u events=%lu", tool + 4,
             static_cast<unsigned>(hits), static_cast<unsigned long>(events));
  } else {
    snprintf(line, sizeof line, "ERR %s %s events=%lu", tool + 4,
             why ? why : "failed", static_cast<unsigned long>(events));
  }
  snprintf(data, sizeof data, "{\"hits\":%u,\"events\":%lu}",
           static_cast<unsigned>(hits), static_cast<unsigned long>(events));
  divrt::emitDone(tool, "start", s_cseq, code == divcore::OK, code, line, data, ms);
  divrt::setTool(tool, "idle");
  Serial.printf("[svc] %s done hits=%u events=%lu ms=%u\n", tool,
                static_cast<unsigned>(hits), static_cast<unsigned long>(events),
                static_cast<unsigned>(ms));
}

uint16_t startPassive(uint8_t cbKind, bool activeScan, const divcore::CmdIn& cmd,
                      const char** busyGroup) {
  if (s_mode != M_IDLE) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  const char* tool = (cbKind == 2) ? kAirtagTool : kSkimmerTool;
  const char* owner = (cbKind == 2) ? kAirtagOwner : kSkimmerOwner;
  if (!divrt::acquire(divrt::GRP_RADIO, owner)) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  s_mode = (cbKind == 2) ? M_AIRTAG : M_SKIMMER;
  s_cseq = cmd.cseq;
  s_startMs = millis();
  s_stopReq = false;
  s_err = false;
  s_n = 0;
  s_haveResult = false;
  portENTER_CRITICAL(&s_mux);
  s_head = 0;
  s_tail = 0;
  s_events = 0;
  s_overflow = 0;
  portEXIT_CRITICAL(&s_mux);
  if (!takeScan()) {
    finishPassive(divcore::HW_FAULT, "ble stack");
    return divcore::HW_FAULT;
  }
  s_cbKind = cbKind;
  s_captureOn = true;
  s_scan->setActiveScan(activeScan);
  s_scan->setMaxResults(0);
  s_scan->setAdvertisedDeviceCallbacks(&s_sniffCb, true);
  if (!s_scan->start(0, nullptr, false)) {
    finishPassive(divcore::HW_FAULT, "scan start");
    return divcore::HW_FAULT;
  }
  divrt::setTool(tool, "running");
  Serial.printf("[svc] %s start heap=%u\n", tool,
                static_cast<unsigned>(ESP.getFreeHeap()));
  return divcore::OK;
}

void advBurst() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (!adv) return;
  if (s_advKind == ADV_SOUR) {
    NimBLEAdvertisementData d = SourApple::getOAdvertisementData();
    adv->setAdvertisementData(d);
    adv->start();
  } else if (s_advKind == ADV_AIRTAG) {
    uint8_t packet[31];
    uint8_t mac[6];
    AirTagSpoofer::buildPayloadForService(s_advModel, packet, mac);
    NimBLEAdvertisementData d;
    d.addData(reinterpret_cast<char*>(packet), sizeof packet);
    adv->setAdvertisementData(d);
    adv->start();
  } else if (!adv->isAdvertising()) {
    adv->start();
  }
  ++s_advTx;
  s_advLastBurstMs = millis();
}

uint16_t startAdv(AdvKind kind, const divcore::CmdIn& cmd, const char** busyGroup) {
  if (s_mode != M_IDLE) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  const char* tool = (kind == ADV_SPOOFER) ? kSpooferTool
                     : (kind == ADV_SOUR)   ? kSourTool
                                            : kAirSpoofTool;
  if (!divrt::acquire(divrt::GRP_RADIO, tool)) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  if (!ensureBleStackReady()) {
    divrt::release(tool);
    return divcore::HW_FAULT;
  }
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (!adv) {
    divrt::release(tool);
    return divcore::HW_FAULT;
  }
  s_mode = M_ADV;
  s_advKind = kind;
  s_advTool = tool;
  s_cseq = cmd.cseq;
  s_startMs = millis();
  s_advStartMs = millis();
  s_stopReq = false;
  s_advTx = 0;
  s_advLastBurstMs = 0;
  s_advLastEventMs = millis();
  s_n = 0;
  s_haveResult = false;
  divble::setAdvertiseOverride(true);
  adv->stop();
  adv->removeServices();
  adv->reset();
  // Do not leak the RF-Lab control name in the scan response while spoofing.
  adv->setName("");
  adv->setScanResponse(false);
  {
    // reset() clears the library flags but not the controller's scan-response
    // buffer; the previous RF-Lab-DIV name kept leaking in scan responses.
    NimBLEAdvertisementData empty;
    adv->setScanResponseData(empty);
  }
  adv->addServiceUUID(kAdvUuid);
  adv->setMinInterval(0x20);
  adv->setMaxInterval(0x20);
  adv->setMinPreferred(0x20);
  adv->setMaxPreferred(0x20);
  if (kind == ADV_SPOOFER) {
    BleSpoofer::deviceType = s_advDevice;
    BleSpoofer::setAdvertisingData();
    NimBLEAdvertisementData d = BleSpoofer::getAdvertismentData();
    adv->setAdvertisementData(d);
  }
  advBurst();
  divrt::setTool(tool, "running");
  return divcore::OK;
}

void finishAdv(uint16_t code, const char* why) {
  const uint32_t ms = millis() - s_advStartMs;
  const char* tool = s_advTool;
  const uint32_t tx = s_advTx;
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (adv) adv->stop();
  divble::setAdvertiseOverride(false);
  divble::restoreAdvertising();
  s_mode = M_IDLE;
  s_stopReq = false;
  char line[120];
  char data[96];
  if (code == divcore::OK) {
    snprintf(line, sizeof line, "OK %s stopped (%s) tx=%lu", tool,
             why ? why : "-", static_cast<unsigned long>(tx));
  } else {
    snprintf(line, sizeof line, "ERR %s %s tx=%lu", tool, why ? why : "failed",
             static_cast<unsigned long>(tx));
  }
  snprintf(data, sizeof data, "{\"tx\":%lu,\"stopped\":1}",
           static_cast<unsigned long>(tx));
  divrt::emitDone(tool, "start", s_cseq, code == divcore::OK, code, line, data, ms);
  divrt::setTool(tool, "idle");
  divrt::release(tool);
  s_advTool = "";
}

bool owns_(const char* tool) {
  return tool && strncmp(tool, "ble.", 4) == 0 && strcmp(tool, "ble.jammer") != 0;
}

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
  if (s_mode == M_AIRTAG || s_mode == M_SKIMMER) {
    if (feature_active) {
      finishPassive(divcore::BUSY, "aborted legacy");
      return;
    }
    if (s_stopReq) {
      finishPassive(divcore::OK, "client stop");
      return;
    }
    SniffEv ev;
    bool any = false;
    while (popEvent(&ev)) {
      upsertPassiveRow(ev);
      any = true;
    }
    if (any && now - s_lastEmitMs >= kEventPeriodMs) {
      s_lastEmitMs = now;
      char line[120];
      sniffLine(ev, line, sizeof line);
      char data[64];
      snprintf(data, sizeof data, "{\"events\":%lu,\"hits\":%u}",
               static_cast<unsigned long>(s_events), static_cast<unsigned>(s_n));
      divrt::emit("rx", toolForMode(), "start", s_cseq, 1, divcore::OK, line, data, 0);
    }
    if (!s_scan->isScanning()) s_scan->start(0, nullptr, false);
    divrt::setTool(toolForMode(), "running", 0, 0, now - s_startMs);
    return;
  }
  if (s_mode == M_ADV) {
    if (feature_active) {
      finishAdv(divcore::BUSY, "aborted legacy");
      return;
    }
    if (s_stopReq) {
      finishAdv(divcore::OK, "client stop");
      return;
    }
    if (now - s_advStartMs >= kAdvMaxMs) {
      finishAdv(divcore::OK, "60s limit");
      return;
    }
    if (s_advKind != ADV_SPOOFER) {
      const uint32_t period = (s_advKind == ADV_SOUR) ? kSourAdvMs : kAirAdvMs;
      if (now - s_advLastBurstMs >= period) advBurst();
    } else {
      NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
      if (adv && !adv->isAdvertising()) adv->start();
    }
    divrt::setTool(s_advTool, "running", 0, 0, now - s_advStartMs);
    if (now - s_advLastEventMs >= 500) {
      s_advLastEventMs = now;
      char line[120];
      char data[64];
      snprintf(line, sizeof line, "TX %s tx=%lu", s_advTool,
               static_cast<unsigned long>(s_advTx));
      snprintf(data, sizeof data, "{\"tx\":%lu}",
               static_cast<unsigned long>(s_advTx));
      divrt::emit("tx", s_advTool, "start", s_cseq, 1, 0, line, data);
    }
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
  if (strcmp(cmd.action, "stop") == 0) {
    // Idempotent for every ble.* tool: always OK.
    if (s_mode != M_IDLE) s_stopReq = true;   // finished in tick_()
    else {
      const char* o = divrt::owner();
      if (o && o[0] && strncmp(o, "ble.", 4) == 0) divrt::release(o);
      // Never stomp another tool's header: only clear the state we own.
      if (strcmp(divcore::state().tool.id, cmd.tool) == 0)
        divrt::setTool(cmd.tool, "idle");
    }
    return divcore::OK;
  }
  if (strcmp(cmd.tool, kSniffTool) == 0) {
    if (strcmp(cmd.action, "sniff") == 0) return startSniff(cmd, busyGroup);
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }
  if (strcmp(cmd.tool, kScanTool) == 0) {
    if (strcmp(cmd.action, "scan") == 0) return startScan(cmd, busyGroup);
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }
  if (strcmp(cmd.tool, kAirtagTool) == 0) {
    if (strcmp(cmd.action, "start") == 0)
      return startPassive(2, false, cmd, busyGroup);
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }
  if (strcmp(cmd.tool, kSkimmerTool) == 0) {
    if (strcmp(cmd.action, "start") == 0)
      return startPassive(3, true, cmd, busyGroup);
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }
  if (strcmp(cmd.tool, kSpooferTool) == 0) {
    if (strcmp(cmd.action, "start") != 0) {
      if (why && whyN) snprintf(why, whyN, "action");
      return divcore::UNSUPPORTED;
    }
    int dev = 1;
    const divcore::ParamVal* p = findParam(cmd, "device");
    if (p) {
      const int v = p->is_num ? static_cast<int>(p->num + 0.5)
                              : (p->is_str ? atoi(p->s) : 0);
      if (v < 1 || v > 21) {
        if (why && whyN) snprintf(why, whyN, "param:device");
        return divcore::BAD_PARAM;
      }
      dev = v;
    }
    s_advDevice = dev;
    return startAdv(ADV_SPOOFER, cmd, busyGroup);
  }
  if (strcmp(cmd.tool, kSourTool) == 0) {
    if (strcmp(cmd.action, "start") == 0) return startAdv(ADV_SOUR, cmd, busyGroup);
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }
  if (strcmp(cmd.tool, kAirSpoofTool) == 0) {
    if (strcmp(cmd.action, "start") != 0) {
      if (why && whyN) snprintf(why, whyN, "action");
      return divcore::UNSUPPORTED;
    }
    int model = 0;
    const divcore::ParamVal* p = findParam(cmd, "model");
    if (p) {
      if (p->is_str) {
        if (strcmp(p->s, "alt") == 0) model = 1;
        else if (strcmp(p->s, "airtag") != 0) {
          if (why && whyN) snprintf(why, whyN, "param:model");
          return divcore::BAD_PARAM;
        }
      } else if (p->is_num) {
        model = static_cast<int>(p->num + 0.5) == 1 ? 1 : 0;
      } else {
        if (why && whyN) snprintf(why, whyN, "param:model");
        return divcore::BAD_PARAM;
      }
    }
    s_advModel = model;
    return startAdv(ADV_AIRTAG, cmd, busyGroup);
  }
  if (why && whyN) snprintf(why, whyN, "legacy");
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
  } else if (tool && (strcmp(tool, kAirtagTool) == 0 || strcmp(tool, kSkimmerTool) == 0)) {
    const bool running = (strcmp(tool, kAirtagTool) == 0) ? (s_mode == M_AIRTAG)
                                                           : (s_mode == M_SKIMMER);
    len = snprintf(out, n, "{\"state\":\"%s\",\"count\":%u}",
                   running ? "running" : (s_err ? "error" : "idle"),
                   static_cast<unsigned>(s_n));
  } else if (tool && strcmp(tool, kSpooferTool) == 0) {
    const bool running = s_mode == M_ADV && s_advKind == ADV_SPOOFER;
    len = snprintf(out, n, "{\"state\":\"%s\",\"device\":%d,\"tx\":%lu}",
                   running ? "running" : "idle", s_advDevice,
                   static_cast<unsigned long>(s_advTx));
  } else if (tool && (strcmp(tool, kSourTool) == 0 || strcmp(tool, kAirSpoofTool) == 0)) {
    const bool running = s_mode == M_ADV &&
                         ((strcmp(tool, kSourTool) == 0 && s_advKind == ADV_SOUR) ||
                          (strcmp(tool, kAirSpoofTool) == 0 && s_advKind == ADV_AIRTAG));
    len = snprintf(out, n, "{\"state\":\"%s\",\"tx\":%lu}",
                   running ? "running" : "idle",
                   static_cast<unsigned long>(s_advTx));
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
