// ir.record / ir.universal service (IRremoteESP8266 2.8.6, pinned).
//
// Hardware (evidence 2026-12-05 §1.14/§3.1): IR RX = GPIO21, IR TX = GPIO14 at
// 38 kHz. The same two pins are nRF24 #3 CE/CSN, which is why every function here
// holds divrt::GRP_IR and why div_rt maps ir.* to that group (contract §2.4).
//
// What is reused from the vendored upstream code (firmware-div/src/ir.cpp):
//   * the same IRrecv/IRsend classes and pin macros (IR_RX_PIN / IR_TX_PIN /
//     IR_DEFAULT_KHZ),
//   * the decode-then-resume() pattern (ir.cpp pollCapture(), lines ~1099-1180)
//     including the repeat-frame filter,
//   * resultToHumanReadableBasic()/typeToString() for the protocol name.
// Not reused: the legacy feature's static panel state, its 512-entry raw buffer
// and its auto-repeat sender. This service keeps one decoded frame per `record`.
//
// Timing: `record` is fully non-blocking (it enables the receiver and polls in
// tick). `send` is a software-bit-banged IR frame, so one call blocks for the
// protocol's minimum command length - NEC ~108 ms (kNecMinCommandLength = 193 x
// 560 us), Samsung ~55 ms, Sony 12/15/20 ~45 ms, Coolix ~100 ms. That is the
// protocol's own frame length, not a hang; it is bounded and reported with ms.
//
// The IR LED's effectiveness on a given TV/AC is NOT measured on this unit: the
// built-in table below is documented vendor/protocol codes, not a verified
// compatibility list.

#include <Arduino.h>
#include <IRrecv.h>
#include <IRremoteESP8266.h>
#include <IRsend.h>
#include <IRutils.h>
#include <SD.h>
#include <stdio.h>
#include <string.h>

#include "div_rt.h"
#include "div_services.h"
#include "div_svc.h"
#include "div_svc_sys.h"
#include "shared.h"
#include "utils.h"

namespace divsvc {
namespace {

constexpr uint16_t kRecvPin = IR_RX_PIN;   // GPIO21 on DIV V2
constexpr uint16_t kSendPin = IR_TX_PIN;   // GPIO14 on DIV V2
constexpr uint16_t kKhz = IR_DEFAULT_KHZ;  // 38 kHz

// Legacy ir.cpp uses IRrecv's default timer (kDefaultESP32Timer == 3); pick a
// different hardware timer so enabling one receiver cannot steal the other's.
constexpr uint8_t kRecvTimer = 2;
constexpr uint16_t kRecvBuf = 512;  // decode-only; no 1024-tick raw panel here

// Bound the listen window below the descriptor's 30 s action timeout.
constexpr uint32_t kRecordMaxMs = 20000;

IRrecv s_recv(kRecvPin, kRecvBuf, kTimeoutMs, false, kRecvTimer);
IRsend s_send(kSendPin);
decode_results s_results;

// ── last decoded frame ─────────────────────────────────────────────────────
constexpr char kIrDir[] = "/ir";
constexpr size_t kIrFileSize = 30;
static const char kIrMagic[6] = {'D', 'I', 'V', 'I', 'R', '1'};

decode_type_t g_type = decode_type_t::UNKNOWN;
uint64_t g_value = 0;
uint16_t g_bits = 0;
bool g_has = false;

const char* g_recordState = "idle";
const char* g_sendState = "idle";
char g_lastSend[20] = "";
const char* g_savedState = "idle";
char g_savedName[40] = "";

// Vendored upstream ESP32-DIV saved-profile format (firmware-div/src/ir.cpp
// IRSavedProfile/IrCaptureHeader, packed, little-endian):
//   0 u32 magic 0x31525249 ("IRR1"), 4 u16 version, 6 u16 khz, 8 u16 rawLen,
//   10 u8 decodeType, 11 u8 reserved, 12 u16 bits, 14 u64 value, 22 char name[16],
//   then rawLen x u16 timings. We read it so old upstream SD cards remain usable;
// DIVIR1 (30 B) files keep the protocol codec path.
constexpr uint32_t kUpstreamIrMagic = 0x31525249UL;
constexpr size_t kUpstreamIrHdr = 38;
constexpr uint16_t kMaxRawTimings = 512;

// ── built-in universal profiles ─────────────────────────────────────────────
// Documented vendor/protocol codes only; NOT verified against real appliances on
// this unit. NEC address/command layout: 0x20DF10EF = LG "power", 0xE0E040BF =
// Samsung "power", Sony 12-bit 0xA90 = Sony "power", Coolix 24-bit 0xB27BE0 is a
// split-AC "power" frame used by several Gree/Midea-family units.
struct Preset {
  const char* id;
  decode_type_t type;
  uint16_t bits;
  uint64_t value;
  uint16_t repeat;
};
const Preset kPresets[] = {
    {"tv_lg", decode_type_t::NEC, 32, 0x20DF10EFULL, 0},
    {"tv_samsung", decode_type_t::NEC, 32, 0xE0E040BFULL, 0},
    {"tv_sony", decode_type_t::SONY, 12, 0xA90ULL, 1},
    {"ac_coolix", decode_type_t::COOLIX, 24, 0xB27BE0ULL, 0},
};
constexpr int kPresetCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));

// ── job ────────────────────────────────────────────────────────────────────
enum class Job : uint8_t { None, Record, Save, Send, ListSaved, SendSaved };
Job g_job = Job::None;
char g_jobTool[24] = "";
char g_jobAction[16] = "";
uint32_t g_jobCseq = 0;
uint32_t g_jobStartMs = 0;
bool g_groupHeld = false;

// Send request
Preset g_sendPreset{};
bool g_sendFromSaved = false;
bool g_recordStarted = false;

const divcore::ParamVal* findParam(const divcore::CmdIn& c, const char* k) {
  for (int i = 0; i < c.nparams; ++i)
    if (strcmp(c.params[i].k, k) == 0) return &c.params[i];
  return nullptr;
}

void armJob(Job j, const divcore::CmdIn& c) {
  g_job = j;
  g_jobCseq = c.cseq;
  snprintf(g_jobTool, sizeof g_jobTool, "%s", c.tool);
  snprintf(g_jobAction, sizeof g_jobAction, "%s", c.action);
  g_jobStartMs = millis();
}

void releaseGroup() {
  if (!g_groupHeld) return;
  divrt::release(g_jobTool);
  g_groupHeld = false;
}

void finish(bool ok, uint16_t code, const char* line, const char* data) {
  divrt::emitDone(g_jobTool, g_jobAction, g_jobCseq, ok ? 1 : 0, code, line, data,
                  millis() - g_jobStartMs);
  g_job = Job::None;
}

const char* protoName(decode_type_t t) {
  static char buf[16];
  snprintf(buf, sizeof buf, "%s", typeToString(t).c_str());
  return buf;
}

// ── file format (30 B, little-endian; documented for /ir/ir_<millis>.bin) ───
//  0..5  "DIVIR1"
//  6     version (1)
//  7     decode_type_t numeric (informational)
//  8..23 protocol name, ASCII, NUL padded (authoritative for resend)
//  24..25 bits, LE u16
//  26..29 value low 32 bits, LE u32
void encodeIrFile(uint8_t* b) {
  memset(b, 0, kIrFileSize);
  memcpy(b, kIrMagic, sizeof kIrMagic);
  b[6] = 1;
  b[7] = static_cast<uint8_t>(g_type);
  snprintf(reinterpret_cast<char*>(b + 8), 16, "%s", typeToString(g_type).c_str());
  b[24] = static_cast<uint8_t>(g_bits & 0xFF);
  b[25] = static_cast<uint8_t>((g_bits >> 8) & 0xFF);
  const uint32_t v = static_cast<uint32_t>(g_value & 0xFFFFFFFFULL);
  b[26] = static_cast<uint8_t>(v & 0xFF);
  b[27] = static_cast<uint8_t>((v >> 8) & 0xFF);
  b[28] = static_cast<uint8_t>((v >> 16) & 0xFF);
  b[29] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

bool decodeIrFile(const uint8_t* b, size_t n, Preset* out, bool* valueWide) {
  if (n != kIrFileSize) return false;
  if (memcmp(b, kIrMagic, sizeof kIrMagic) != 0 || b[6] != 1) return false;
  char name[17];
  memcpy(name, b + 8, 16);
  name[16] = '\0';
  const uint16_t bits = static_cast<uint16_t>(b[24] | (b[25] << 8));
  const uint32_t value = static_cast<uint32_t>(b[26]) | (static_cast<uint32_t>(b[27]) << 8) |
                         (static_cast<uint32_t>(b[28]) << 16) |
                         (static_cast<uint32_t>(b[29]) << 24);
  decode_type_t t = decode_type_t::UNKNOWN;
  if (name[0]) {
    for (int i = 0; i <= static_cast<int>(decode_type_t::kLastDecodeType); ++i) {
      const decode_type_t cand = static_cast<decode_type_t>(i);
      if (strcmp(typeToString(cand).c_str(), name) == 0) { t = cand; break; }
    }
  } else {
    t = static_cast<decode_type_t>(b[7]);
  }
  if (t == decode_type_t::UNKNOWN) return false;
  out->id = "saved";
  out->type = t;
  out->bits = bits;
  out->value = value;
  out->repeat = 0;
  if (valueWide) *valueWide = (bits > 32);
  return true;
}

// Only protocols whose exact frame length/timing the send path can reproduce are
// resendable; anything else is reported as unsupported instead of guessing.
bool sendFrame(decode_type_t t, uint64_t value, uint16_t bits, uint16_t repeat) {
  switch (t) {
    case decode_type_t::NEC:
      s_send.sendNEC(value, bits, repeat);
      return true;
    case decode_type_t::SONY:
      if (bits != 12 && bits != 15 && bits != 20) return false;
      s_send.sendSony(value, bits, repeat);
      return true;
    case decode_type_t::SAMSUNG:
      s_send.sendSAMSUNG(value, bits, repeat);
      return true;
    case decode_type_t::LG:
      s_send.sendLG(value, bits, repeat);
      return true;
    case decode_type_t::RC5:
      s_send.sendRC5(value, bits, repeat);
      return true;
    case decode_type_t::RC6:
      s_send.sendRC6(value, bits, repeat);
      return true;
    case decode_type_t::COOLIX:
      if (bits % 8 != 0) return false;
      s_send.sendCOOLIX(value, bits, repeat);
      return true;
    default:
      return false;
  }
}

// Newest saved profile: names are ir_<millis>.bin, so the lexicographic maximum
// is the most recent capture. Bounded scan (32 rows).
bool newestSavedIr(char* out, size_t n) {
  const int cnt = sdio::list(kIrDir, 32, ".bin");
  if (cnt <= 0) return false;
  const SdRow* best = nullptr;
  for (int i = 0; i < sdRows(); ++i) {
    const SdRow* r = sdRow(i);
    if (!r) continue;
    if (!best || strcmp(r->name, best->name) > 0) best = r;
  }
  if (!best) return false;
  snprintf(out, n, "%s", best->name);
  return true;
}

bool validSavedIrName(const char* s) {
  if (!s) return false;
  const size_t n = strlen(s);
  if (n < 5 || n > 32) return false;
  if (strchr(s, '/') || strstr(s, "..")) return false;
  if (strcmp(s + n - 4, ".bin") != 0) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = s[i];
    if (c < 0x20 || c > 0x7e) return false;
  }
  return true;
}

// Send one /ir/*.bin saved profile. Handles both DIVIR1 (our 30-byte protocol
// codec format) and the vendored upstream IrCaptureHeader + raw timing format
// (sent with IRremoteESP8266's sendRaw, reusing the upstream feature's format).
bool sendSavedIrFile(const char* name, char* proto, size_t protoN, char* err, size_t errN) {
  char path[48];
  snprintf(path, sizeof path, "%s/%s", kIrDir, name);
  static uint8_t buf[kUpstreamIrHdr + kMaxRawTimings * 2];
  size_t n = 0;
  const sdio::Err e = sdio::readFile(path, buf, sizeof buf, &n);
  if (e != sdio::E_OK) {
    snprintf(err, errN, "%s", e == sdio::E_TOOBIG ? "FILE TOO BIG" : sdio::errName(e));
    return false;
  }
  auto u16 = [&](size_t o) -> uint16_t {
    return static_cast<uint16_t>(buf[o] | (static_cast<uint16_t>(buf[o + 1]) << 8));
  };
  if (n >= sizeof kIrMagic && memcmp(buf, kIrMagic, sizeof kIrMagic) == 0) {
    Preset p;
    bool wide = false;
    if (!decodeIrFile(buf, n, &p, &wide)) {
      snprintf(err, errN, "BAD IR FILE");
      return false;
    }
    if (wide) {
      snprintf(err, errN, "IR FILE >32B VALUE");
      return false;
    }
    s_send.begin();
    if (!sendFrame(p.type, p.value, p.bits, p.repeat)) {
      snprintf(err, errN, "PROTO NOT RESENDABLE");
      return false;
    }
    if (proto && protoN) snprintf(proto, protoN, "%s", typeToString(p.type).c_str());
    return true;
  }
  if (n >= kUpstreamIrHdr &&
      (static_cast<uint32_t>(buf[0]) | (static_cast<uint32_t>(buf[1]) << 8) |
       (static_cast<uint32_t>(buf[2]) << 16) | (static_cast<uint32_t>(buf[3]) << 24)) ==
          kUpstreamIrMagic) {
    const uint16_t version = u16(4);
    const uint16_t khz = u16(6);
    const uint16_t rawLen = u16(8);
    if (version != 1 || khz == 0 || khz > 100 || rawLen == 0 ||
        rawLen > kMaxRawTimings || n < kUpstreamIrHdr + static_cast<size_t>(rawLen) * 2) {
      snprintf(err, errN, "BAD IR FILE");
      return false;
    }
    static uint16_t raw[kMaxRawTimings];
    for (uint16_t i = 0; i < rawLen; ++i) raw[i] = u16(kUpstreamIrHdr + i * 2);
    char hname[17];
    memcpy(hname, buf + 22, 16);
    hname[16] = '\0';
    s_send.begin();
    s_send.sendRaw(raw, rawLen, khz);
    if (proto && protoN) snprintf(proto, protoN, "%s", hname[0] ? hname : "RAW");
    return true;
  }
  snprintf(err, errN, "BAD IR FILE");
  return false;
}

void emitRxEvent(const char* tool, const char* action, uint32_t cseq) {
  char line[121];
  char data[128];
  snprintf(line, sizeof line, "RX %s bits=%u value=0x%08lX", protoName(g_type),
           static_cast<unsigned>(g_bits), static_cast<unsigned long>(g_value & 0xFFFFFFFFULL));
  snprintf(data, sizeof data, "{\"proto\":\"%s\",\"bits\":%u,\"value\":%lu}",
           protoName(g_type), static_cast<unsigned>(g_bits),
           static_cast<unsigned long>(g_value & 0xFFFFFFFFULL));
  divrt::emit("rx", tool, action, cseq, 1, 0, line, data);
}

bool owns_(const char* tool) { return strncmp(tool, "ir.", 3) == 0; }

void begin_() {}

// STOP is handled before the busy gate: div_services.cpp lets actions with
// stop=1 bypass the resource-group gate (contract §3.9), and a stop that
// terminates a running session must report on that session's action/cseq.
uint16_t handleStop(const divcore::CmdIn& c) {
  char line[121];
  // Job-based test (not g_recordStarted) so a stop that arrives between the ack
  // and the first tick still tears the session down instead of leaving it armed.
  if (strcmp(c.tool, "ir.record") == 0 && g_job == Job::Record) {
    if (g_recordStarted) s_recv.disableIRIn();
    g_recordStarted = false;
    g_recordState = g_has ? "ready" : "idle";
    snprintf(line, sizeof line, "OK record stopped bits=%u", static_cast<unsigned>(g_bits));
    divrt::emitDone("ir.record", "record", g_jobCseq, 1, divcore::OK, line,
                    "{\"stopped\":1}", millis() - g_jobStartMs);
    g_job = Job::None;
    releaseGroup();
    return divcore::OK;
  }
  if (strcmp(c.tool, "ir.record") == 0) {
    snprintf(line, sizeof line, "OK stop (idle)");
    divrt::emitDone("ir.record", c.action, c.cseq, 1, divcore::OK, line,
                    "{\"stopped\":1}", 0);
    return divcore::OK;
  }
  if (strcmp(c.tool, "ir.saved") == 0) {
    g_savedState = "idle";
    if (g_job == Job::SendSaved || g_job == Job::ListSaved) {
      divrt::emitDone("ir.saved", g_jobAction, g_jobCseq, 1, divcore::OK,
                      "OK saved stopped", "{\"stopped\":1}", millis() - g_jobStartMs);
      g_job = Job::None;
      releaseGroup();
    } else {
      divrt::emitDone("ir.saved", c.action, c.cseq, 1, divcore::OK, "OK stop (idle)",
                      "{\"stopped\":1}", 0);
    }
    return divcore::OK;
  }
  // ir.universal: a `send` is a bounded software-bitbang that only runs inside
  // tick(), so a stop observed between two ticks means the send already finished.
  g_sendState = "idle";
  if (g_job == Job::Send) {
    divrt::emitDone("ir.universal", "send", g_jobCseq, 1, divcore::OK, "OK send stopped",
                    "{\"stopped\":1}", millis() - g_jobStartMs);
    g_job = Job::None;
    releaseGroup();
    return divcore::OK;
  }
  releaseGroup();
  snprintf(line, sizeof line, "OK stop (idle)");
  divrt::emitDone("ir.universal", c.action, c.cseq, 1, divcore::OK, line,
                  "{\"stopped\":1}", 0);
  g_job = Job::None;
  return divcore::OK;
}

uint16_t dispatch_(const divcore::CmdIn& c, char* why, size_t whyN,
                   const char** busyGroup) {
  if (strcmp(c.action, "stop") == 0) return handleStop(c);

  if (g_job != Job::None) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    if (why && whyN) snprintf(why, whyN, "ir busy");
    return divcore::BUSY;
  }

  if (strcmp(c.tool, "ir.saved") == 0) {
    if (strcmp(c.action, "list") == 0) {
      g_savedState = "listing";
      armJob(Job::ListSaved, c);
      return divcore::OK;
    }
    if (strcmp(c.action, "send") == 0) {
      const divcore::ParamVal* p = findParam(c, "profile");
      if (!p || !p->is_str || !validSavedIrName(p->s)) {
        if (why && whyN) snprintf(why, whyN, "param:profile");
        return divcore::BAD_PARAM;
      }
      if (!divrt::acquire(divrt::GRP_IR, "ir.saved")) {
        if (busyGroup) *busyGroup = divrt::heldNames();
        return divcore::BUSY;
      }
      g_groupHeld = true;
      snprintf(g_savedName, sizeof g_savedName, "%s", p->s);
      armJob(Job::SendSaved, c);
      return divcore::OK;
    }
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }

  if (strcmp(c.tool, "ir.record") == 0) {
    if (strcmp(c.action, "record") == 0) {
      if (!divrt::acquire(divrt::GRP_IR, "ir.record")) {
        if (busyGroup) *busyGroup = divrt::heldNames();
        return divcore::BUSY;
      }
      g_groupHeld = true;
      g_recordState = "recording";
      g_recordStarted = false;
      armJob(Job::Record, c);
      return divcore::OK;
    }
    if (strcmp(c.action, "save") == 0) {
      if (!g_has) {
        if (why && whyN) snprintf(why, whyN, "no code");
        return divcore::BAD_PARAM;
      }
      armJob(Job::Save, c);
      return divcore::OK;
    }
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }

  if (strcmp(c.tool, "ir.universal") == 0) {
    if (strcmp(c.action, "send") != 0) {
      if (why && whyN) snprintf(why, whyN, "action");
      return divcore::UNSUPPORTED;
    }
    const divcore::ParamVal* p = findParam(c, "profile");
    if (!p || !p->is_str || !p->s[0]) {
      if (why && whyN) snprintf(why, whyN, "param:profile");
      return divcore::BAD_PARAM;
    }
    g_sendFromSaved = (strcmp(p->s, "saved") == 0);
    g_sendPreset = Preset{};
    if (!g_sendFromSaved) {
      bool found = false;
      for (int i = 0; i < kPresetCount; ++i) {
        if (strcmp(p->s, kPresets[i].id) == 0) { g_sendPreset = kPresets[i]; found = true; break; }
      }
      if (!found) {
        if (why && whyN) snprintf(why, whyN, "param:profile");
        return divcore::BAD_PARAM;
      }
    }
    if (!divrt::acquire(divrt::GRP_IR, "ir.universal")) {
      if (busyGroup) *busyGroup = divrt::heldNames();
      return divcore::BUSY;
    }
    g_groupHeld = true;
    g_sendState = "sending";
    armJob(Job::Send, c);
    return divcore::OK;
  }

  if (why && whyN) snprintf(why, whyN, "tool");
  return divcore::UNSUPPORTED;
}

void startRecord() {
  pinMode(kRecvPin, INPUT);
  s_recv.enableIRIn();
  g_jobStartMs = millis();
}

void finishRecord() {
  s_recv.disableIRIn();
  g_recordState = g_has ? "ready" : "idle";
  releaseGroup();
}

void tick_(uint32_t now) {
  if (g_job == Job::None) return;

  if (g_job == Job::ListSaved) {
    const int cnt = sdio::list(kIrDir, 32, ".bin");
    char line[121];
    char data[64];
    if (cnt < 0) {
      const sdio::Err e = sdio::lastErr();
      g_savedState = "error";
      const char* msg = (e == sdio::E_NOCARD) ? "SD ABSENT"
                        : (e == sdio::E_NODIR) ? "OK /ir empty (no dir)"
                                               : "SD LIST FAILED";
      snprintf(line, sizeof line, "%s", msg);
      snprintf(data, sizeof data, "{\"count\":0}");
      finish(e == sdio::E_NODIR, e == sdio::E_NODIR ? divcore::OK : divcore::HW_FAULT,
             line, data);
      return;
    }
    g_savedState = cnt ? "ready" : "idle";
    snprintf(line, sizeof line, "OK /ir files=%d", cnt);
    snprintf(data, sizeof data, "{\"count\":%d}", cnt);
    finish(true, divcore::OK, line, data);
    return;
  }
  if (g_job == Job::SendSaved) {
    char proto[24] = "";
    char err[32] = "";
    if (!divrt::sdPresent() ||
        !sendSavedIrFile(g_savedName, proto, sizeof proto, err, sizeof err)) {
      g_savedState = "error";
      releaseGroup();
      finish(false, divcore::HW_FAULT, err[0] ? err : "NO IR FILE", "{\"sent\":0}");
      return;
    }
    g_savedState = "ready";
    char line[121];
    char data[160];
    snprintf(line, sizeof line, "OK saved %s %s", g_savedName, proto);
    snprintf(data, sizeof data, "{\"sent\":1,\"profile\":\"%s\",\"proto\":\"%s\"}",
             g_savedName, proto);
    releaseGroup();
    finish(true, divcore::OK, line, data);
    return;
  }

  if (g_job == Job::Record) {
    // Enable on the first tick so dispatch() stays under the 10 ms budget.
    if (!g_recordStarted) {
      g_recordStarted = true;
      startRecord();
      divrt::setTool("ir.record", "running", 1, 0, 0);
      return;
    }
    if (now - g_jobStartMs >= kRecordMaxMs) {
      g_recordStarted = false;
      finishRecord();
      g_recordState = "error";
      finish(false, divcore::TIMEOUT, "TIMEOUT no IR frame in 20s", "{\"proto\":\"\"}");
      return;
    }
    if (s_recv.decode(&s_results)) {
      // A repeat frame carries no new value; keep the original capture.
      if (s_results.repeat) {
        s_recv.resume();
        return;
      }
      g_type = s_results.decode_type;
      g_value = s_results.value;
      g_bits = s_results.bits;
      g_has = (g_type != decode_type_t::UNKNOWN);
      s_recv.resume();
      if (!g_has) return;

      char line[121];
      char data[128];
      snprintf(line, sizeof line, "OK record %s bits=%u value=0x%08lX", protoName(g_type),
               static_cast<unsigned>(g_bits),
               static_cast<unsigned long>(g_value & 0xFFFFFFFFULL));
      snprintf(data, sizeof data, "{\"proto\":\"%s\",\"bits\":%u,\"value\":%lu}",
               protoName(g_type), static_cast<unsigned>(g_bits),
               static_cast<unsigned long>(g_value & 0xFFFFFFFFULL));
      emitRxEvent(g_jobTool, g_jobAction, g_jobCseq);
      g_recordStarted = false;
      finishRecord();
      finish(true, divcore::OK, line, data);
    }
    return;
  }

  if (g_job == Job::Save) {
    uint8_t buf[kIrFileSize];
    encodeIrFile(buf);
    if (!divrt::sdPresent()) {
      g_recordState = "error";
      finish(false, divcore::HW_FAULT, "SD ABSENT", "{\"saved\":0}");
      return;
    }
    if (sdio::ensureDir(kIrDir) != sdio::E_OK) {
      g_recordState = "error";
      finish(false, divcore::HW_FAULT, "SD SAVE FAILED", "{\"saved\":0}");
      return;
    }
    char path[32];
    snprintf(path, sizeof path, "%s/ir_%lu.bin", kIrDir,
             static_cast<unsigned long>(millis()));
    const sdio::Err e = sdio::writeFile(path, buf, sizeof buf);
    char line[121];
    char data[96];
    if (e != sdio::E_OK) {
      g_recordState = "error";
      snprintf(line, sizeof line, "SD SAVE FAILED %s", sdio::errName(e));
      finish(false, divcore::HW_FAULT, line, "{\"saved\":0}");
      return;
    }
    g_recordState = "ready";
    snprintf(line, sizeof line, "OK save %s %s", path, protoName(g_type));
    snprintf(data, sizeof data, "{\"saved\":1,\"path\":\"%s\",\"proto\":\"%s\"}", path,
             protoName(g_type));
    finish(true, divcore::OK, line, data);
    return;
  }

  if (g_job == Job::Send) {
    if (g_sendFromSaved) {
      char name[40];
      if (!divrt::sdPresent() || !newestSavedIr(name, sizeof name)) {
        g_sendState = "idle";
        releaseGroup();
        finish(false, divcore::HW_FAULT, "NO IR FILE", "{\"sent\":0}");
        return;
      }
      char proto[24] = "";
      char err[32] = "";
      if (!sendSavedIrFile(name, proto, sizeof proto, err, sizeof err)) {
        g_sendState = "idle";
        releaseGroup();
        finish(false, divcore::BAD_PARAM, err, "{\"sent\":0}");
        return;
      }
      g_sendState = "idle";
      snprintf(g_lastSend, sizeof g_lastSend, "saved");
      char line[121];
      char data[160];
      snprintf(line, sizeof line, "OK send saved %s", proto);
      snprintf(data, sizeof data, "{\"sent\":1,\"profile\":\"saved\",\"proto\":\"%s\"}",
               proto);
      releaseGroup();
      finish(true, divcore::OK, line, data);
      return;
    }
    Preset p = g_sendPreset;
    s_send.begin();
    const bool sent = sendFrame(p.type, p.value, p.bits, p.repeat);
    g_sendState = "idle";
    if (!sent) {
      releaseGroup();
      finish(false, divcore::BAD_PARAM, "PROTO NOT RESENDABLE", "{\"sent\":0}");
      return;
    }
    snprintf(g_lastSend, sizeof g_lastSend, "%s", p.id);
    char line[121];
    char data[128];
    snprintf(line, sizeof line, "OK send %s %s bits=%u", g_lastSend,
             typeToString(p.type).c_str(), static_cast<unsigned>(p.bits));
    snprintf(data, sizeof data,
             "{\"sent\":1,\"profile\":\"%s\",\"proto\":\"%s\",\"bits\":%u}", g_lastSend,
             typeToString(p.type).c_str(), static_cast<unsigned>(p.bits));
    releaseGroup();
    finish(true, divcore::OK, line, data);
    return;
  }

}

size_t status_(const char* tool, char* out, size_t n) {
  if (!n) return 0;
  divcore::Json j(out, n);
  if (strcmp(tool, "ir.record") == 0) {
    j.ch('{');
    j.key("state"); j.str(g_recordState);
    j.raw(",\"proto\":"); j.str(g_has ? protoName(g_type) : "");
    j.raw(",\"bits\":"); j.unum(static_cast<unsigned long long>(g_has ? g_bits : 0));
    j.ch('}');
  } else if (strcmp(tool, "ir.universal") == 0) {
    j.ch('{');
    j.key("state"); j.str(g_sendState);
    j.raw(",\"last\":"); j.str(g_lastSend);
    j.ch('}');
  } else if (strcmp(tool, "ir.saved") == 0) {
    j.ch('{');
    j.key("state"); j.str(g_savedState);
    j.raw(",\"count\":"); j.unum(static_cast<unsigned long long>(sdRows()));
    j.ch('}');
  } else {
    j.raw("{}");
  }
  j.size();
  return j.len;
}

}  // namespace

const Service kIrService = {"ir", owns_, begin_, tick_, dispatch_, status_};

const IrInfo& irInfo() {
  static IrInfo info{};
  snprintf(info.proto, sizeof info.proto, "%s", g_has ? protoName(g_type) : "");
  info.bits = g_has ? g_bits : 0;
  info.value = g_has ? static_cast<uint32_t>(g_value & 0xFFFFFFFFULL) : 0;
  info.valid = g_has ? 1 : 0;
  return info;
}

}  // namespace divsvc
