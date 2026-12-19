// DIV core: portable (no Arduino) registry, caps/gate, draft-1 envelope,
// state snapshot, event ring and command validation.
// Contract: docs/06-div-ui-contract.md §2–§4; implementation plan:
// firmware-div/docs/mvp1-design.md.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace divcore {

// ── caps ────────────────────────────────────────────────────────────────────
enum Cap : uint32_t {
  CAP_DISPLAY = 1u << 0, CAP_TOUCH = 1u << 1, CAP_PCF = 1u << 2,
  CAP_I2C = 1u << 3,     CAP_SD = 1u << 4,    CAP_IR = 1u << 5,
  CAP_LED = 1u << 6,     CAP_CC1101 = 1u << 7, CAP_NRF24 = 1u << 8,
  CAP_WIFI = 1u << 9,    CAP_BLE = 1u << 10,  CAP_HTTP = 1u << 11,
  CAP_SSE = 1u << 12,    CAP_SERIAL = 1u << 13, CAP_GPS = 1u << 14,
  CAP_RFID = 1u << 15,   CAP_BATTERY = 1u << 16,
};
uint32_t capBit(const char* name);   // 0 when unknown

// ── tool descriptors (generated into div_tools.h) ───────────────────────────
struct ParamDef {
  const char* k;
  const char* t;        // enum|range|bool|text|ref
  const char* v;        // comma-separated enum values ("" when unused)
  double min_v, max_v, step_v, def_v;
  const char* def_s;    // enum/ref/text defaults ("" when unused)
  uint8_t req;
  const char* unit;
  uint16_t maxlen;
  const char* kind;     // ref: subghz|ir|file
};
struct ActionDef {
  const char* k;
  const char* label;
  uint8_t danger, arm, confirm, stop, result;  // result: 0=event 1=none
  uint32_t timeout_ms;
};
struct StatusDef { const char* k; const char* t; const char* v; const char* unit; };
struct StreamDef {
  const char* k;        // log|table|spectrum|map
  uint16_t max;
  const StatusDef* fields;   // table only
  uint8_t nfields;
};
struct LimitsDef { double max_hz; uint16_t buf; uint32_t timeout_ms; };
struct ToolDef {
  const char* id;
  const char* name;
  const char* cat;
  uint32_t caps;
  uint8_t danger;
  uint8_t legacy;       // 1 = still served by the vendored while()-loop feature
  uint8_t phone_only;
  const ParamDef* params;   uint8_t nparams;
  const ActionDef* actions; uint8_t nactions;
  const StatusDef* status;  uint8_t nstatus;
  const StreamDef* stream;  // nullptr = none
  LimitsDef limits;
};

int toolCount();
const ToolDef* toolAt(int i);
const ToolDef* findTool(const char* id);
const ActionDef* findAction(const ToolDef& t, const char* k);

// ── gate ────────────────────────────────────────────────────────────────────
enum Gate : uint8_t { GATE_OK = 0, GATE_CAP_MISSING = 1, GATE_BUSY = 2 };
Gate gateOf(const ToolDef& t, uint32_t caps);
const char* gateName(Gate g);

// ── envelopes ───────────────────────────────────────────────────────────────
enum Code : uint16_t {
  OK = 0, BAD_JSON = 1, BAD_VERSION = 2, UNKNOWN_TOOL = 3, UNKNOWN_ACTION = 4,
  BAD_PARAM = 5, CAP_MISSING = 6, BUSY = 7, NOT_ARMED = 8, DANGER_CONFIRM = 9,
  TIMEOUT = 10, QUEUE_FULL = 11, AUTH_REQUIRED = 12, PIN_WRONG = 13,
  OTA_TARGET = 14, HW_FAULT = 15, UNSUPPORTED = 16, RATE_LIMIT = 17,
  LINK_LOST = 18,
};
const char* codeName(uint16_t code);

// Single sequence generator shared by every transport.
uint32_t nextSeq();
// Highest sequence number handed out (0 before the first envelope).
uint32_t lastSeq();

// ── JSON writer ─────────────────────────────────────────────────────────────
struct Json {
  char* buf;
  size_t cap;
  size_t len;
  bool ok;
  explicit Json(char* b, size_t c) : buf(b), cap(c), len(0), ok(true) {}
  void raw(const char* s);
  void ch(char c);
  void str(const char* s);
  void num(long long v);
  void unum(unsigned long long v);
  void dbl(double v, uint8_t decimals);
  void key(const char* k) { str(k); ch(':'); }
  void size() { if (len < cap) buf[len] = '\0'; else if (cap) buf[cap - 1] = '\0'; }
};

// ── runtime state (filled by div_rt.cpp) ────────────────────────────────────
struct NetState {
  const char* mode;
  uint8_t ap_on, has_creds, sta_connected;
  char ap_ssid[24], ap_ip[16], sta_ip[16];
  int16_t rssi;
};
struct BleState { uint8_t on, conn, pin_set; char name[24]; };
struct SysState {
  uint32_t heap_free_b, heap_min_b, heap_max_block_b, psram_b, boot_ms;
  uint8_t sd_mounted;
  uint32_t sd_mount_hz;
};
struct RfState { uint32_t mask; uint8_t busy; char groups[48]; char owner[48]; };
struct ToolState { char id[48]; const char* state; uint8_t armed; uint16_t progress; uint32_t elapsed_ms; };
struct Counters { uint32_t event_drop, conn_drop, cmd_reject; };
struct LastState { const char* kind; char tool[48]; uint32_t ms; };
struct State {
  uint32_t uptime_ms;
  NetState net;
  BleState ble;
  SysState sys;
  RfState rf;
  ToolState tool;
  Counters counters;
  LastState last;
};
State& state();
size_t stateJson(Json& j, const State& s);

// Hello metadata supplied by the firmware build and current caps.
struct HelloInfo {
  const char* fw;
  const char* build;
  const char* ui;
  const char* target;   // "div"
  const char* board;    // "esp32-div-v2"
  uint32_t caps;
  const char* caps_measured;
  uint32_t heap_free_b;
  uint32_t uptime_ms;
  uint8_t pin_required;
  uint8_t auth;
};
size_t helloJson(Json& j, const HelloInfo& h);
// Streaming split of helloJson for devices with a tight heap (the full hello is
// ~12.4 KB; the console streams it in small chunks instead of one 16 KB buffer).
size_t helloHeadJson(Json& j, const HelloInfo& h);
size_t helloToolJson(Json& j, const ToolDef& t, const HelloInfo& h, bool comma);
size_t helloTailJson(Json& j, const HelloInfo& h);
size_t toolsJson(Json& j, uint32_t caps, uint8_t withGate);
// One full descriptor (BLE `get tools` pages stream item by item).
size_t toolJsonAt(Json& j, int idx, uint32_t caps, uint8_t withGate);
size_t capsJson(Json& j, uint32_t caps, const HelloInfo& h, const State& s);

// ── events ──────────────────────────────────────────────────────────────────
struct Event {
  uint32_t seq;
  uint32_t cseq;
  const char* kind;      // rx tx done err arm disarm link sys
  char tool[48];
  char action[24];
  uint8_t ok;
  uint16_t code;
  uint32_t ms;
  char line[120];
  char data[192];        // raw JSON object text, "{}" when empty
};
void eventPush(const Event& e);              // assigns seq, stores ring
size_t eventJson(Json& j, const Event& e);
size_t eventsJson(Json& j, uint32_t since, uint8_t* too_old);  // replay ring
// Chronological iteration over the ring (oldest first) without a big buffer;
// The BLE transport streams events one by one.
int eventsCount();
const Event* eventsAt(int index);
uint32_t eventsCursor();

// ── cmd parse / validate ────────────────────────────────────────────────────
struct ParamVal {
  char k[16];
  uint8_t is_str, is_num, is_bool;
  char s[64];
  double num;
  uint8_t b;
};
struct CmdIn {
  uint32_t cseq;
  char tool[48];
  char action[24];
  uint8_t arm;
  uint8_t has_confirm;
  char confirm[24];
  ParamVal params[8];
  uint8_t nparams;
  uint8_t has_v;
  uint32_t v;
};
// One scratch buffer for serial, BLE and TFT on the main loop. parseCmd()
// clears it; direct builders must clear it too. Never retain it after dispatch
// and ack, or access it from a transport callback.
CmdIn& commandScratch();
// Returns OK or BAD_JSON/BAD_VERSION; `why` gets a short ASCII reason.
uint16_t parseCmd(const char* json, CmdIn* out, char* why, size_t whyLen);
// Returns OK or UNKNOWN_TOOL/UNKNOWN_ACTION/BAD_PARAM/NOT_ARMED/DANGER_CONFIRM.
uint16_t validateCmd(const CmdIn& c, uint32_t caps, const char** what, char* why, size_t whyLen);
// Serializes the ack; code as returned by dispatch/validate.
size_t ackJson(Json& j, const CmdIn& c, uint16_t code, uint8_t accepted,
               const char* busyGroup, uint32_t ms, const char* why);

}  // namespace divcore
