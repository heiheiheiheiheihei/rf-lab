// TFT tool panels (R4/R5) for ESP32-DIV V2: one generic descriptor panel (all
// 49 tools) plus six specialized panels (wifi.scan, ble.scan, nrf.scanner,
// subghz.replay, ir.record, sys.settings).
//
// Contract: docs/06-div-ui-contract.md §4 (descriptor schema), §5.4 (generic
// fallback: params/actions/status from the descriptor, gate text instead of
// hiding tools, `arm=1 ∧ confirm=<action>` only where the descriptor asks for
// it). Design: firmware-div/docs/mvp1-design.md §1/§4.
//
// Layering: ui_shell.cpp owns TFT ownership and calls open()/loop()/close();
// this file owns only drawing + input, and every action leaves as a
// divcore::CmdIn through divsvc::dispatch(). No RF driver is touched here.
#include "ui_tool.h"

#include <Arduino.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <TFT_eSPI.h>

#include "Touchscreen.h"
#include "div_core.h"
#include "div_rt.h"
#include "div_services.h"
#include "div_tools.h"
#include "ui_shell.h"
#include "ui_tokens.h"
#include "utils.h"

extern TFT_eSPI tft;

namespace uitool {
namespace {

// ── geometry: 240x320 portrait, same rhythm as ui_shell.cpp ────────────────
constexpr int16_t kW = 240;
constexpr int16_t kStatusH = 18;
constexpr int16_t kHeadNameY = 19;   // font 2
constexpr int16_t kHeadIdY = 37;     // font 1
constexpr int16_t kHeadCapsY = 47;
constexpr int16_t kHeadGateY = 57;
constexpr int16_t kHeadRuleY = 66;
constexpr int16_t kListY = 70;
constexpr int16_t kRowH = 34;        // 5 rows -> 70..240 (touch rows are 30 px)
constexpr int kListRows = 5;
constexpr int16_t kListBottom = kListY + kRowH * kListRows;
constexpr int16_t kBand1Y = 244;
constexpr int16_t kBand2Y = 254;
constexpr int16_t kFooterY = 268;
constexpr int16_t kFooterH = 48;
constexpr int16_t kTableY = 80;      // specialized tables: caption at 70
constexpr int16_t kTableRowH = 31;
constexpr uint32_t kKeyDebounceMs = 220;
constexpr uint32_t kTouchLockMs = 260;
constexpr uint32_t kReleaseStableMs = 300;
constexpr uint32_t kPaintMs = 200;   // <=5 Hz
constexpr uint32_t kForcePaintMs = 1000;
constexpr uint32_t kArmTtlMs = 15000;
constexpr uint32_t kConfirmMs = 900;

enum class Kind : uint8_t {
  Generic, WifiScan, BleScan, NrfSpectrum, SubghzReplay, IrRecord, SysSettings,
};

enum : uint8_t { FB_BACK = 0, FB_STOP = 1, FB_ACT = 2, FB_TOGGLE = 3 };

struct Rect {
  int16_t x, y, w, h;
  bool hit(int16_t px, int16_t py) const {
    return px >= x && px < x + w && py >= y && py < y + h;
  }
};

struct FootBtn {
  uint8_t kind;
  int8_t ai;    // FB_ACT/FB_STOP target action, FB_TOGGLE start action
  int8_t ai2;   // FB_TOGGLE stop action
};

enum class PType : uint8_t { Enum, Range, Bool, Text, Ref, Bad };

struct PVal {
  char s[32];   // enum/text/ref current value
  double num;   // range
  uint8_t b;    // bool
};

// ── state ──────────────────────────────────────────────────────────────────
bool s_active = false;
const divcore::ToolDef* s_t = nullptr;
int s_tool = -1;
Kind s_kind = Kind::Generic;
int s_focus = 0;
int s_top = 0;
PVal s_pv[8];
FootBtn s_foot[4];
int s_nfoot = 0;
int s_armAction = -1;
uint32_t s_armAt = 0;
int s_confAction = -1;
uint32_t s_confAt = 0;
char s_msg[48];
bool s_msgErr = false;
uint32_t s_msgAt = 0;
uint32_t s_cseq = 0;      // per-panel session counter, one cmd at a time
uint32_t s_paintAt = 0;
uint32_t s_paintForceAt = 0;
uint32_t s_sig = 0;
uint32_t s_lastKeyAt = 0;
bool s_touchHeld = false;
int16_t s_touchStartY = 0;
int16_t s_touchLastY = 0;
int16_t s_touchX = 0;
int16_t s_touchY = 0;
bool s_touchMoved = false;
uint32_t s_touchUpAt = 0;
uint8_t s_inject = 0;     // serial test hook bits (U D L R S)
char s_status[384];       // last statusJson() body
char s_evLine[64];        // last event line from the ring
uint32_t s_evCursor = 0;

const char* kCapNames[17] = {
    "display", "touch", "pcf", "i2c", "sd", "ir", "led", "cc1101", "nrf24",
    "wifi", "ble", "http", "sse", "serial", "gps", "rfid", "battery"};

// forward declarations (draw pipeline is shared by input handlers)
void refreshAll();
void paintNow();

// ── small helpers ──────────────────────────────────────────────────────────
void textAt(int16_t x, int16_t y, uint8_t font, uint16_t fg, uint16_t bg,
            uint8_t datum, const char* s) {
  tft.setTextDatum(datum);
  tft.setTextFont(font);
  tft.setTextColor(fg, bg);
  tft.drawString(s, x, y);
}

// Square corners + 1px stroke, no round rects (DIV style rules).
void panel(const Rect& r, uint16_t border, uint16_t fill) {
  tft.fillRect(r.x, r.y, r.w, r.h, fill);
  tft.drawRect(r.x, r.y, r.w, r.h, border);
}

void cornerBadge(const Rect& r, uint16_t color) {
  tft.fillRect(r.x + r.w - 16, r.y + 2, 16, 3, color);
  tft.fillRect(r.x + r.w - 3, r.y + 2, 3, 16, color);
}

// Truncate to a pixel budget for the fixed 6 px (font 1) / 8 px (font 2) cells.
void fit(char* out, size_t n, const char* s, int maxPx, uint8_t font) {
  if (!out || !n) return;
  if (!s) s = "";
  const int cw = (font >= 2) ? 8 : 6;
  const size_t maxc = static_cast<size_t>(maxPx / cw);
  const size_t len = strlen(s);
  if (len <= maxc) {
    snprintf(out, n, "%s", s);
    return;
  }
  if (maxc <= 3) {
    out[0] = '\0';
    return;
  }
  snprintf(out, n, "%.*s..", static_cast<int>(maxc - 2), s);
}

void fmtNum(double v, char* out, size_t n) {
  const long long iv = static_cast<long long>(v);
  if (v == static_cast<double>(iv)) snprintf(out, n, "%lld", iv);
  else snprintf(out, n, "%g", v);
}

void fmtSize(uint32_t b, char* out, size_t n) {
  if (b >= 1024u * 1024u) snprintf(out, n, "%.1fM", static_cast<double>(b) / (1024.0 * 1024.0));
  else if (b >= 1024u) snprintf(out, n, "%uK", static_cast<unsigned>(b / 1024u));
  else snprintf(out, n, "%uB", static_cast<unsigned>(b));
}

// Flat JSON object reader: "key" -> scalar text (strings unquoted). Enough for
// statusJson() bodies and event items, keeps ArduinoJson out of the draw path.
bool jsonField(const char* js, const char* key, char* out, size_t n) {
  if (!js || !key || !out || !n) return false;
  char pat[24];
  snprintf(pat, sizeof pat, "\"%s\"", key);
  const char* p = strstr(js, pat);
  if (!p) return false;
  p += strlen(pat);
  while (*p == ' ' || *p == '\t') ++p;
  if (*p != ':') return false;
  ++p;
  while (*p == ' ' || *p == '\t') ++p;
  size_t o = 0;
  if (*p == '"') {
    ++p;
    while (*p && *p != '"' && o + 1 < n) {
      if (*p == '\\' && p[1]) ++p;
      out[o++] = *p++;
    }
  } else {
    while (*p && *p != ',' && *p != '}' && o + 1 < n) out[o++] = *p++;
  }
  out[o] = '\0';
  return true;
}

PType ptype(const divcore::ParamDef& p) {
  if (!p.t) return PType::Bad;
  if (p.t[0] == 'e' && p.t[1] == 'n') return PType::Enum;
  if (p.t[0] == 'r' && p.t[1] == 'a') return PType::Range;
  if (p.t[0] == 'b') return PType::Bool;
  if (p.t[0] == 't') return PType::Text;
  if (p.t[0] == 'r' && p.t[1] == 'e') return PType::Ref;
  return PType::Bad;
}

int enumCount(const divcore::ParamDef& p) {
  if (!p.v || !p.v[0]) return 0;
  int n = 0;
  for (const char* s = p.v;;) {
    ++n;
    const char* c = strchr(s, ',');
    if (!c) break;
    s = c + 1;
  }
  return n;
}

bool enumAt(const divcore::ParamDef& p, int idx, char* out, size_t n) {
  if (!out || !n) return false;
  out[0] = '\0';
  int i = 0;
  for (const char* s = p.v; s && *s; ++i) {
    const char* c = strchr(s, ',');
    const size_t len = c ? static_cast<size_t>(c - s) : strlen(s);
    if (i == idx) {
      if (len + 1 > n) return false;
      memcpy(out, s, len);
      out[len] = '\0';
      return true;
    }
    if (!c) break;
    s = c + 1;
  }
  return false;
}

int enumIndexOf(const divcore::ParamDef& p, const char* v) {
  int i = 0;
  for (const char* s = p.v; s && *s; ++i) {
    const char* c = strchr(s, ',');
    const size_t len = c ? static_cast<size_t>(c - s) : strlen(s);
    if (strlen(v) == len && strncmp(s, v, len) == 0) return i;
    if (!c) break;
    s = c + 1;
  }
  return 0;
}

// ── status / event mirrors ────────────────────────────────────────────────
void refreshStatus() {
  if (!s_t) return;
  divsvc::statusJson(s_t->id, s_status, sizeof s_status);
  s_status[sizeof s_status - 1] = '\0';
  if (s_status[0] != '{') snprintf(s_status, sizeof s_status, "{}");
}

bool statusVal(const char* k, char* out, size_t n) {
  if (!jsonField(s_status, k, out, n)) return false;
  return out[0] != '\0';
}

// Pulls new events from the shared ring: one eventsJson() call per paint (the
// ring is the only place the emitted `line` text lives).
void pollEvents() {
  char buf[448];
  divcore::Json j(buf, sizeof buf);
  uint8_t tooOld = 0;
  divcore::eventsJson(j, s_evCursor, &tooOld);
  const char* cur = strstr(buf, "\"cursor\":");
  if (cur) s_evCursor = static_cast<uint32_t>(strtoul(cur + 9, nullptr, 10));
  else s_evCursor = divcore::lastSeq();  // truncated: skip ahead
  const char* last = nullptr;
  const char* p = buf;
  while ((p = strstr(p, "\"line\":\"")) != nullptr) {
    last = p + 8;
    ++p;
  }
  if (!last) return;
  size_t o = 0;
  while (last[o] && last[o] != '"' && o + 1 < sizeof s_evLine) {
    s_evLine[o] = last[o];
    ++o;
  }
  s_evLine[o] = '\0';
}

void setMsg(const char* s, bool err) {
  snprintf(s_msg, sizeof s_msg, "%s", s ? s : "");
  s_msgErr = err;
  s_msgAt = millis();
}

// ── descriptor row model ──────────────────────────────────────────────────
int tableCount() {
  if (!s_t || !s_t->stream || strcmp(s_t->stream->k, "table") != 0) return 0;
  // Only the SD file manager publishes a row snapshot for the TFT
  // (divsvc::sdRows, "Snapshot rows for TFT/Web specialized panels"). wifi/ble
  // tables have their own specialized panels; a profile table such as
  // subghz.saved would need a /subghz listing, so it stays on the Web panel
  // instead of mirroring the wrong directory.
  if (strcmp(s_t->cat, "sys") != 0) return 0;
  return divsvc::sdRows();
}

int contentRows() {
  if (!s_t) return 0;
  switch (s_kind) {
    case Kind::WifiScan: return divsvc::wifiRows();
    case Kind::BleScan: return divsvc::bleRows();
    case Kind::NrfSpectrum: return 0;
    case Kind::SubghzReplay: return s_t->nparams;  // freq / repeat
    case Kind::IrRecord: return 0;
    case Kind::SysSettings: return s_t->nparams;   // brightness / theme / accent
    default:
      return s_t->nparams + s_t->nactions + s_t->nstatus + tableCount();
  }
}

int clampFocus() {
  const int total = contentRows() + s_nfoot;
  if (total <= 0) {
    s_focus = 0;
    return 0;
  }
  if (s_focus < 0) s_focus = 0;
  if (s_focus >= total) s_focus = total - 1;
  return total;
}

void ensureVisible(int n) {
  const int maxTop = (n > kListRows) ? n - kListRows : 0;
  if (s_focus < n) {
    if (s_focus < s_top) s_top = s_focus;
    else if (s_focus >= s_top + kListRows) s_top = s_focus - kListRows + 1;
  }
  if (s_top > maxTop) s_top = maxTop;
  if (s_top < 0) s_top = 0;
}

bool busyConflict() {
  if (!s_t) return false;
  const uint8_t g = divrt::groupsFor(s_t->id);
  if (!g || !(divrt::heldGroups() & g)) return false;
  const divcore::State& st = divcore::state();
  // Holding the groups for *this* tool is "running", not a conflict.
  if (strcmp(st.tool.id, s_t->id) == 0 && st.tool.state && strcmp(st.tool.state, "idle") != 0)
    return false;
  const char* o = divrt::owner();
  return !o || strcmp(o, s_t->id) != 0;
}

bool gateOk() { return s_t && divcore::gateOf(*s_t, divrt::caps()) == divcore::GATE_OK; }

bool runningState() {
  char st[20];
  if (statusVal("state", st, sizeof st)) {
    if (strcmp(st, "scanning") == 0 || strcmp(st, "running") == 0 ||
        strcmp(st, "recording") == 0 || strcmp(st, "replaying") == 0 ||
        strcmp(st, "capturing") == 0 || strcmp(st, "sending") == 0 ||
        strcmp(st, "listing") == 0)
      return true;
    return false;
  }
  const divcore::State& s = divcore::state();
  return strcmp(s.tool.id, s_t->id) == 0 && s.tool.state && strcmp(s.tool.state, "idle") != 0;
}

int actionIndex(const char* k) {
  if (!s_t || !k) return -1;
  for (int i = 0; i < s_t->nactions; ++i)
    if (strcmp(s_t->actions[i].k, k) == 0) return i;
  return -1;
}

int stopActionIndex() {
  if (!s_t) return -1;
  for (int i = 0; i < s_t->nactions; ++i)
    if (s_t->actions[i].stop) return i;
  return -1;
}

void addFoot(uint8_t kind, int ai, int ai2) {
  if (s_nfoot >= 4) return;
  s_foot[s_nfoot].kind = kind;
  s_foot[s_nfoot].ai = static_cast<int8_t>(ai);
  s_foot[s_nfoot].ai2 = static_cast<int8_t>(ai2);
  ++s_nfoot;
}

void buildFooter() {
  s_nfoot = 0;
  addFoot(FB_BACK, -1, -1);
  switch (s_kind) {
    case Kind::WifiScan: {
      addFoot(FB_TOGGLE, actionIndex("scan"), stopActionIndex());
      break;
    }
    case Kind::BleScan: {
      addFoot(FB_TOGGLE, actionIndex("scan"), stopActionIndex());
      break;
    }
    case Kind::NrfSpectrum: {
      addFoot(FB_TOGGLE, actionIndex("start"), stopActionIndex());
      break;
    }
    case Kind::SubghzReplay: {
      addFoot(FB_ACT, actionIndex("capture"), -1);
      addFoot(FB_ACT, actionIndex("replay"), -1);
      addFoot(FB_STOP, stopActionIndex(), -1);
      break;
    }
    case Kind::IrRecord: {
      addFoot(FB_ACT, actionIndex("record"), -1);
      addFoot(FB_ACT, actionIndex("save"), -1);
      addFoot(FB_STOP, stopActionIndex(), -1);
      break;
    }
    case Kind::SysSettings: {
      addFoot(FB_ACT, actionIndex("apply"), -1);
      break;
    }
    default: {
      const int stop = stopActionIndex();
      if (stop >= 0) addFoot(FB_STOP, stop, -1);
      break;
    }
  }
  // Drop buttons whose action is missing (descriptor changed under us).
  for (int i = 0; i < s_nfoot; ++i) {
    const FootBtn& b = s_foot[i];
    const bool needsAction = (b.kind == FB_ACT || b.kind == FB_STOP || b.kind == FB_TOGGLE);
    if (needsAction && b.ai < 0) {
      for (int k = i; k + 1 < s_nfoot; ++k) s_foot[k] = s_foot[k + 1];
      --s_nfoot;
      --i;
    }
  }
}

Rect footRect(int i, int n) {
  if (n >= 4) return Rect{static_cast<int16_t>(4 + i * 58), kFooterY, 55, kFooterH};
  if (n == 3) return Rect{static_cast<int16_t>(4 + i * 78), kFooterY, 75, kFooterH};
  if (n == 2) return Rect{static_cast<int16_t>(4 + i * 117), kFooterY, 113, kFooterH};
  return Rect{4, kFooterY, 232, kFooterH};
}

const char* footLabel(int i) {
  const FootBtn& b = s_foot[i];
  if (b.kind == FB_BACK) return "BACK";
  if (b.kind == FB_STOP) return "STOP";
  const divcore::ActionDef& a = s_t->actions[b.ai];
  if (b.kind == FB_TOGGLE && runningState() && b.ai2 >= 0)
    return s_t->actions[b.ai2].label ? s_t->actions[b.ai2].label : s_t->actions[b.ai2].k;
  if (s_armAction == b.ai) return "ARM";
  if (s_confAction == b.ai && millis() < s_confAt) return "CONFIRM";
  return a.label ? a.label : a.k;
}

// ── drawing: shared frame ─────────────────────────────────────────────────
void drawStatusRow() {
  tft.fillRect(0, 0, kW, kStatusH, DIV_COLOR_PANEL);
  tft.drawFastHLine(0, kStatusH - 1, kW, DIV_COLOR_LINE);
  char buf[28];
  snprintf(buf, sizeof buf, "DIV // %s", s_t->cat ? s_t->cat : "TOOL");
  textAt(4, 5, 1, DIV_COLOR_AMBER, DIV_COLOR_PANEL, TL_DATUM, buf);

  snprintf(buf, sizeof buf, "HEAP %uK", static_cast<unsigned>(ESP.getFreeHeap() / 1024));
  tft.setTextDatum(TR_DATUM);
  tft.setTextFont(1);
  tft.setTextColor(DIV_COLOR_KHAKI, DIV_COLOR_PANEL);
  tft.drawString(buf, kW - 4, 5);
  const int16_t heapW = static_cast<int16_t>(tft.textWidth(buf));

  snprintf(buf, sizeof buf, "SD %s", divrt::sdPresent() ? "OK" : "--");
  tft.setTextColor(divrt::sdPresent() ? DIV_COLOR_GREEN : DIV_COLOR_MUTED, DIV_COLOR_PANEL);
  tft.drawString(buf, kW - 12 - heapW, 5);
  tft.setTextDatum(TL_DATUM);
}

void capsLine(char* out, size_t n) {
  out[0] = '\0';
  size_t used = 0;
  for (int i = 0; i < 17; ++i) {
    if (!(s_t->caps & (1u << i))) continue;
    const char* name = kCapNames[i];
    const size_t len = strlen(name);
    if (used + len + 2 >= n) break;
    if (used) out[used++] = ',';
    memcpy(out + used, name, len);
    used += len;
    out[used] = '\0';
  }
  if (!used) snprintf(out, n, "-");
}

void missingLine(char* out, size_t n) {
  out[0] = '\0';
  const uint32_t caps = divrt::caps();
  size_t used = 0;
  for (int i = 0; i < 17; ++i) {
    if ((s_t->caps & (1u << i)) && !(caps & (1u << i))) {
      const char* name = kCapNames[i];
      const size_t len = strlen(name);
      if (used + len + 2 >= n) break;
      if (used) out[used++] = ',';
      memcpy(out + used, name, len);
      used += len;
      out[used] = '\0';
    }
  }
}

void headerRight(char* out, size_t n) {
  switch (s_kind) {
    case Kind::WifiScan: snprintf(out, n, "%s AP %d", s_t->cat, divsvc::wifiRows()); break;
    case Kind::BleScan: snprintf(out, n, "%s DEV %d", s_t->cat, divsvc::bleRows()); break;
    case Kind::NrfSpectrum: snprintf(out, n, "%s BIN 128", s_t->cat); break;
    default: snprintf(out, n, "CAT %s", s_t->cat); break;
  }
}

void drawHeader() {
  tft.fillRect(0, kStatusH, kW, kHeadRuleY - kStatusH, DIV_COLOR_BASE);
  char buf[64], right[32];

  const uint16_t nameColor = s_t->danger >= 2 ? DIV_COLOR_RED
                            : (s_t->danger == 1 ? DIV_COLOR_AMBER : DIV_COLOR_BONE);
  fit(buf, sizeof buf, s_t->name, 232, 2);
  textAt(6, kHeadNameY, 2, nameColor, DIV_COLOR_BASE, TL_DATUM, buf);

  fit(buf, sizeof buf, s_t->id, 148, 1);
  textAt(6, kHeadIdY, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, buf);
  headerRight(right, sizeof right);
  textAt(234, kHeadIdY, 1, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TR_DATUM, right);

  capsLine(buf, sizeof buf);
  char line[56];
  snprintf(line, sizeof line, "CAPS %s", buf);
  fit(buf, sizeof buf, line, 232, 1);
  textAt(6, kHeadCapsY, 1, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TL_DATUM, buf);

  const char* gate = nullptr;
  uint16_t gateColor = DIV_COLOR_GREEN;
  char miss[24], busy[40];
  missingLine(miss, sizeof miss);
  if (busyConflict()) {
    snprintf(busy, sizeof busy, "BUSY: %s", divrt::heldNames());
    gate = busy;
    gateColor = DIV_COLOR_AMBER;
  } else if (miss[0]) {
    snprintf(busy, sizeof busy, "CAP MISSING: %s", miss);
    gate = busy;
    gateColor = DIV_COLOR_RED;
  } else {
    gate = "CAPS OK";
  }
  fit(buf, sizeof buf, gate, 168, 1);
  textAt(6, kHeadGateY, 1, gateColor, DIV_COLOR_BASE, TL_DATUM, buf);

  snprintf(right, sizeof right, "DANGER %u", static_cast<unsigned>(s_t->danger));
  textAt(234, kHeadGateY, 1,
         s_t->danger >= 2 ? DIV_COLOR_RED : (s_t->danger == 1 ? DIV_COLOR_AMBER : DIV_COLOR_MUTED),
         DIV_COLOR_BASE, TR_DATUM, right);

  tft.drawFastHLine(4, kHeadRuleY, 232, DIV_COLOR_LINE);
}

void drawBand() {
  tft.fillRect(0, 240, kW, kFooterY - 240, DIV_COLOR_BASE);
  char buf[80];
  char line[80];

  uint16_t mc = s_msgErr ? DIV_COLOR_RED : DIV_COLOR_GREEN;
  if (millis() - s_msgAt > 12000) mc = DIV_COLOR_MUTED;
  fit(line, sizeof line, s_msg[0] ? s_msg : "READY", 230, 1);
  textAt(6, kBand1Y, 1, mc, DIV_COLOR_BASE, TL_DATUM, line);

  const char* warn = nullptr;
  uint16_t wc = DIV_COLOR_MUTED;
  if (busyConflict()) {
    snprintf(buf, sizeof buf, "DEVICE BUSY: %s", divrt::owner());
    warn = buf;
    wc = DIV_COLOR_AMBER;
  } else if (s_t->danger >= 2) {
    warn = "AUTHORIZED DEVICES ONLY";
    wc = DIV_COLOR_RED;
  } else if (s_t->danger == 1) {
    warn = "DANGER 1 - TRANSMIT / WRITE";
    wc = DIV_COLOR_AMBER;
  } else if (s_evLine[0]) {
    snprintf(buf, sizeof buf, "EVT %s", s_evLine);
    warn = buf;
    wc = DIV_COLOR_MUTED;
  } else {
    warn = "DANGER 0 - READ ONLY";
  }
  fit(line, sizeof line, warn, 230, 1);
  textAt(6, kBand2Y, 1, wc, DIV_COLOR_BASE, TL_DATUM, line);
}

void drawFooter() {
  const int n = contentRows();
  const int nf = s_nfoot;
  const bool ok = gateOk();
  for (int i = 0; i < nf; ++i) {
    const bool focused = (s_focus == n + i);
    const FootBtn& b = s_foot[i];
    const bool enabled = (b.kind == FB_BACK) || ok;
    Rect r = footRect(i, nf);
    char lab[14];
    fit(lab, sizeof lab, footLabel(i), r.w - 8, nf >= 3 ? 1 : 2);
    const uint16_t fill = enabled ? (focused ? DIV_COLOR_PANEL_3 : DIV_COLOR_PANEL) : DIV_COLOR_INK;
    const uint16_t border = enabled ? (focused ? DIV_COLOR_AMBER : DIV_COLOR_LINE_2) : DIV_COLOR_LINE;
    const uint16_t fg = enabled ? (focused ? DIV_COLOR_AMBER_HI : DIV_COLOR_BONE) : DIV_COLOR_MUTED;
    panel(r, border, fill);
    textAt(r.x + r.w / 2, r.y + r.h / 2, nf >= 3 ? 1 : 2, fg, fill, MC_DATUM, lab);
  }
}

void drawScrollbar(int n, int top) {
  if (n <= kListRows) return;
  const int16_t x = 238;
  const int16_t h = kListRows * kRowH;
  tft.drawFastVLine(x, kListY, h, DIV_COLOR_LINE);
  int th = h * kListRows / n;
  if (th < 14) th = 14;
  const int ty = kListY + (h - th) * top / (n - kListRows);
  tft.fillRect(x - 1, static_cast<int16_t>(ty), 3, static_cast<int16_t>(th), DIV_COLOR_OLIVE);
}

void drawRowFrame(int16_t y, bool focused, int16_t h) {
  const Rect r{4, y, 232, h};
  panel(r, focused ? DIV_COLOR_AMBER : DIV_COLOR_LINE,
        focused ? DIV_COLOR_PANEL_2 : DIV_COLOR_PANEL);
  if (focused) tft.fillRect(r.x + 1, r.y + 1, 3, r.h - 2, DIV_COLOR_AMBER);
  cornerBadge(r, focused ? DIV_COLOR_AMBER : DIV_COLOR_LINE_2);
}

void rowTexts(const Rect& r, bool focused, const char* label, uint16_t lc,
              const char* value, uint16_t vc) {
  const uint16_t bg = focused ? DIV_COLOR_PANEL_2 : DIV_COLOR_PANEL;
  char a[36], b[24];
  fit(a, sizeof a, label, 118, 1);
  fit(b, sizeof b, value, 92, 1);
  textAt(r.x + 10, r.y + (r.h - 8) / 2, 1, lc, bg, TL_DATUM, a);
  textAt(r.x + r.w - 10, r.y + (r.h - 8) / 2, 1, vc, bg, TR_DATUM, b);
}

// ── params ────────────────────────────────────────────────────────────────
void initParams() {
  memset(s_pv, 0, sizeof s_pv);
  for (int i = 0; i < s_t->nparams && i < 8; ++i) {
    const divcore::ParamDef& p = s_t->params[i];
    const PType t = ptype(p);
    if (t == PType::Enum) {
      snprintf(s_pv[i].s, sizeof s_pv[i].s, "%s", p.def_s ? p.def_s : "");
      if (!s_pv[i].s[0]) enumAt(p, 0, s_pv[i].s, sizeof s_pv[i].s);
    } else if (t == PType::Text || t == PType::Ref) {
      snprintf(s_pv[i].s, sizeof s_pv[i].s, "%s", p.def_s ? p.def_s : "");
    }
    s_pv[i].num = p.def_v;
    if (t == PType::Range) {
      if (s_pv[i].num < p.min_v) s_pv[i].num = p.min_v;
      if (s_pv[i].num > p.max_v) s_pv[i].num = p.max_v;
    }
    s_pv[i].b = (p.def_v != 0.0) ? 1 : 0;
  }
}

void paramText(int i, char* out, size_t n) {
  const divcore::ParamDef& p = s_t->params[i];
  const char* u = (p.unit && p.unit[0]) ? p.unit : nullptr;
  switch (ptype(p)) {
    case PType::Enum:
      snprintf(out, n, "%s%s%s", s_pv[i].s, u ? " " : "", u ? u : "");
      break;
    case PType::Range: {
      char num[16];
      fmtNum(s_pv[i].num, num, sizeof num);
      snprintf(out, n, "%s%s%s", num, u ? " " : "", u ? u : "");
      break;
    }
    case PType::Bool:
      snprintf(out, n, "%s", s_pv[i].b ? "ON" : "OFF");
      break;
    default:
      snprintf(out, n, "<PHONE ONLY>");
      break;
  }
}

bool paramStep(int i, int dir) {
  if (!s_t || i < 0 || i >= s_t->nparams) return false;
  const divcore::ParamDef& p = s_t->params[i];
  switch (ptype(p)) {
    case PType::Enum: {
      const int cnt = enumCount(p);
      if (cnt <= 0) return false;
      int idx = enumIndexOf(p, s_pv[i].s);
      idx = (idx + dir + cnt) % cnt;
      enumAt(p, idx, s_pv[i].s, sizeof s_pv[i].s);
      return true;
    }
    case PType::Range: {
      const double step = (p.step_v > 0) ? p.step_v : 1.0;
      double v = s_pv[i].num + dir * step;
      if (v < p.min_v) v = p.min_v;
      if (v > p.max_v) v = p.max_v;
      if (v == s_pv[i].num) return false;
      s_pv[i].num = v;
      return true;
    }
    case PType::Bool:
      s_pv[i].b = s_pv[i].b ? 0 : 1;
      return true;
    default:
      setMsg("PHONE ONLY - NO TFT KEYBOARD", true);
      return false;
  }
}

void drawParamRow(int i, int16_t y) {
  if (!s_t || i < 0 || i >= s_t->nparams) return;
  const bool focused = (s_focus == i);
  const divcore::ParamDef& p = s_t->params[i];
  const Rect r{4, y, 232, 30};
  drawRowFrame(y, focused, 30);
  char val[24];
  paramText(i, val, sizeof val);
  rowTexts(r, focused, p.k, DIV_COLOR_KHAKI, val,
           focused ? DIV_COLOR_AMBER_HI : DIV_COLOR_BONE);
}

void addParam(divcore::CmdIn& c, int i) {
  if (c.nparams >= 8) return;
  const divcore::ParamDef& p = s_t->params[i];
  divcore::ParamVal& v = c.params[c.nparams];
  memset(&v, 0, sizeof v);
  snprintf(v.k, sizeof v.k, "%s", p.k);
  switch (ptype(p)) {
    case PType::Enum:
    case PType::Text:
    case PType::Ref:
      v.is_str = 1;
      snprintf(v.s, sizeof v.s, "%s", s_pv[i].s);
      break;
    case PType::Range:
      v.is_num = 1;
      v.num = s_pv[i].num;
      break;
    case PType::Bool:
      v.is_bool = 1;
      v.b = s_pv[i].b ? 1 : 0;
      break;
    default:
      return;  // unknown type: do not advance nparams
  }
  ++c.nparams;
}

// ── dispatch ──────────────────────────────────────────────────────────────
uint16_t fire(const divcore::ActionDef& a, bool armed) {
  static divcore::CmdIn c;  // ~0.9 KB; keep it off the loop task stack
  memset(&c, 0, sizeof c);
  c.cseq = ++s_cseq;
  snprintf(c.tool, sizeof c.tool, "%s", s_t->id);
  snprintf(c.action, sizeof c.action, "%s", a.k);
  if (armed) {
    c.arm = 1;
    c.has_confirm = 1;
    snprintf(c.confirm, sizeof c.confirm, "%s", a.k);
  }
  for (int i = 0; i < s_t->nparams; ++i) addParam(c, i);

  char why[48];
  why[0] = '\0';
  const char* what = nullptr;
  uint16_t code = divcore::validateCmd(c, divrt::caps(), &what, why, sizeof why);
  if (code == divcore::OK) {
    const char* busy = nullptr;
    code = divsvc::dispatch(c, why, sizeof why, &busy);
  }
  if (code == divcore::OK) {
    snprintf(s_msg, sizeof s_msg, "ACCEPTED %s", a.k);
    s_msgErr = false;
  } else {
    snprintf(s_msg, sizeof s_msg, "%s %s", divcore::codeName(code), why);
    s_msgErr = true;
  }
  s_msgAt = millis();
  Serial.printf("[uitool] %s %s arm=%u -> %s %s\n", s_t->id, a.k,
                armed ? 1u : 0u, divcore::codeName(code), why);
  return code;
}

bool pressAction(int ai, bool paint) {
  if (!s_t || ai < 0 || ai >= s_t->nactions) return false;
  const divcore::ActionDef& a = s_t->actions[ai];
  const uint32_t now = millis();
  if (a.danger && a.arm) {
    if (s_armAction != ai || now - s_armAt > kArmTtlMs) {
      s_armAction = ai;
      s_armAt = now;
      s_confAction = -1;
      setMsg("ARM - PRESS AGAIN TO CONFIRM", false);
      if (paint) paintNow();
      return true;
    }
    s_armAction = -1;
    s_confAction = ai;
    s_confAt = now + kConfirmMs;
    fire(a, true);
    if (paint) paintNow();
    return true;
  }
  s_armAction = -1;
  s_confAction = -1;
  fire(a, false);
  if (paint) paintNow();
  return true;
}

void pressFoot(int i, bool paint) {
  if (i < 0 || i >= s_nfoot) return;
  const FootBtn& b = s_foot[i];
  switch (b.kind) {
    case FB_BACK:
      close();
      return;
    case FB_STOP:
    case FB_ACT:
      pressAction(b.ai, paint);
      return;
    case FB_TOGGLE:
      pressAction((runningState() && b.ai2 >= 0) ? b.ai2 : b.ai, paint);
      return;
  }
}

// ── per-panel drawing ─────────────────────────────────────────────────────
void drawGenericRow(int i, int16_t y) {
  const bool focused = (s_focus == i);
  const int pn = s_t->nparams, an = s_t->nactions, sn = s_t->nstatus;
  if (i < pn) {
    drawParamRow(i, y);
    return;
  }
  const Rect r{4, y, 232, 30};
  drawRowFrame(y, focused, 30);
  char lab[36], val[24];
  if (i < pn + an) {
    const divcore::ActionDef& a = s_t->actions[i - pn];
    snprintf(lab, sizeof lab, "%s", a.label ? a.label : a.k);
    const uint32_t now = millis();
    uint16_t vc = DIV_COLOR_BONE;
    if (s_armAction == i - pn) {
      snprintf(val, sizeof val, "ARM");
      vc = DIV_COLOR_AMBER_HI;
    } else if (s_confAction == i - pn && now < s_confAt) {
      snprintf(val, sizeof val, "CONFIRM");
      vc = DIV_COLOR_RED;
    } else if (a.stop) {
      snprintf(val, sizeof val, "STOP");
      vc = DIV_COLOR_KHAKI;
    } else {
      snprintf(val, sizeof val, "RUN");
      vc = a.danger ? DIV_COLOR_AMBER : DIV_COLOR_GREEN_DIM;
    }
    const uint16_t lc = a.danger >= 2 ? DIV_COLOR_RED
                        : (a.danger == 1 ? DIV_COLOR_AMBER : DIV_COLOR_BONE);
    rowTexts(r, focused, lab, lc, val, vc);
    return;
  }
  if (i < pn + an + sn) {
    const divcore::StatusDef& sd = s_t->status[i - pn - an];
    if (!statusVal(sd.k, val, sizeof val)) {
      val[0] = '\0';
      if (sd.t && sd.t[0] == 'e' && sd.v && sd.v[0]) {
        const char* c = strchr(sd.v, ',');
        const size_t len = c ? static_cast<size_t>(c - sd.v) : strlen(sd.v);
        if (len + 1 < sizeof val) {
          memcpy(val, sd.v, len);
          val[len] = '\0';
        }
      }
      if (!val[0]) snprintf(val, sizeof val, "-");
    }
    if (sd.unit && sd.unit[0]) {
      char tmp[24];
      snprintf(tmp, sizeof tmp, "%s %s", val, sd.unit);
      snprintf(val, sizeof val, "%s", tmp);
    }
    snprintf(lab, sizeof lab, "%s", sd.k);
    rowTexts(r, focused, lab, DIV_COLOR_MUTED, val,
             focused ? DIV_COLOR_AMBER_HI : DIV_COLOR_KHAKI);
    return;
  }
  const divsvc::SdRow* row = divsvc::sdRow(i - pn - an - sn);
  if (!row) return;
  fit(lab, sizeof lab, row->name, 150, 1);
  fmtSize(row->size, val, sizeof val);
  rowTexts(r, focused, lab, DIV_COLOR_BONE, val, DIV_COLOR_KHAKI);
}

void drawGeneric() {
  const int n = contentRows();
  ensureVisible(n);
  for (int r = 0; r < kListRows; ++r) {
    const int i = s_top + r;
    if (i >= n) break;
    drawGenericRow(i, kListY + r * kRowH);
  }
  if (n == 0) textAt(120, 140, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, MC_DATUM, "NO ROWS");
  drawScrollbar(n, s_top);
}

void drawTableHead(const char* a, const char* b, const char* c) {
  textAt(12, kListY, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, a);
  textAt(196, kListY, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TR_DATUM, b);
  textAt(232, kListY, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TR_DATUM, c);
}

uint16_t rssiColor(int16_t rssi) {
  if (rssi >= -60) return DIV_COLOR_GREEN;
  if (rssi >= -75) return DIV_COLOR_KHAKI;
  return DIV_COLOR_MUTED;
}

void drawWifi() {
  const int n = divsvc::wifiRows();
  drawTableHead("SSID", "dBm", "CH");
  ensureVisible(n);
  for (int r = 0; r < kListRows; ++r) {
    const int i = s_top + r;
    if (i >= n) break;
    const divsvc::ApRow* ap = divsvc::wifiRow(i);
    if (!ap) break;
    const int16_t y = kTableY + r * kTableRowH;
    const bool focused = (s_focus == i);
    const uint16_t bg = focused ? DIV_COLOR_PANEL_2 : DIV_COLOR_PANEL;
    drawRowFrame(y, focused, 29);
    char buf[36];
    fit(buf, sizeof buf, ap->ssid, 150, 1);
    textAt(12, y + 10, 1, focused ? DIV_COLOR_AMBER_HI : DIV_COLOR_BONE, bg, TL_DATUM, buf);
    snprintf(buf, sizeof buf, "%d", static_cast<int>(ap->rssi));
    textAt(196, y + 10, 1, rssiColor(ap->rssi), bg, TR_DATUM, buf);
    snprintf(buf, sizeof buf, "%u", static_cast<unsigned>(ap->ch));
    textAt(232, y + 10, 1, DIV_COLOR_KHAKI, bg, TR_DATUM, buf);
  }
  if (n == 0) {
    textAt(120, 140, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, MC_DATUM, "NO RESULTS");
    textAt(120, 154, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, MC_DATUM, "PRESS SCAN");
  }
  drawScrollbar(n, s_top);
}

void drawBle() {
  const int n = divsvc::bleRows();
  drawTableHead("NAME", "MAC", "dBm");
  ensureVisible(n);
  for (int r = 0; r < kListRows; ++r) {
    const int i = s_top + r;
    if (i >= n) break;
    const divsvc::BleRow* row = divsvc::bleRow(i);
    if (!row) break;
    const int16_t y = kTableY + r * kTableRowH;
    const bool focused = (s_focus == i);
    const uint16_t bg = focused ? DIV_COLOR_PANEL_2 : DIV_COLOR_PANEL;
    drawRowFrame(y, focused, 29);
    char buf[36];
    fit(buf, sizeof buf, row->name, 216, 1);
    textAt(12, y + 3, 1, focused ? DIV_COLOR_AMBER_HI : DIV_COLOR_BONE, bg, TL_DATUM, buf);
    fit(buf, sizeof buf, row->mac, 150, 1);
    textAt(12, y + 15, 1, DIV_COLOR_KHAKI, bg, TL_DATUM, buf);
    snprintf(buf, sizeof buf, "%d", static_cast<int>(row->rssi));
    textAt(232, y + 15, 1, rssiColor(row->rssi), bg, TR_DATUM, buf);
  }
  if (n == 0) {
    textAt(120, 140, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, MC_DATUM, "NO RESULTS");
    textAt(120, 154, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, MC_DATUM, "PRESS SCAN");
  }
  drawScrollbar(n, s_top);
}

void drawNrf() {
  const divsvc::NrfInfo& ni = divsvc::nrfInfo();
  const Rect f{4, 68, 232, 128};
  panel(f, DIV_COLOR_LINE_2, DIV_COLOR_INK);
  uint16_t peak = 0;
  int peakBin = 0;
  for (int i = 0; i < 128; ++i) {
    if (ni.hits[i] > peak) {
      peak = ni.hits[i];
      peakBin = i;
    }
  }
  const int16_t base = f.y + f.h - 3;
  tft.drawFastHLine(f.x + 1, base, f.w - 2, DIV_COLOR_LINE);
  for (int i = 0; i < 128; ++i) {
    const int16_t x = static_cast<int16_t>(6 + (i * 228) / 128);
    int hgt = peak ? (static_cast<int>(ni.hits[i]) * 100) / peak : 0;
    if (hgt < 1 && ni.hits[i]) hgt = 1;
    if (!hgt) continue;
    tft.drawFastVLine(x, base - hgt, hgt,
                      (i == peakBin) ? DIV_COLOR_AMBER : DIV_COLOR_GREEN_DIM);
  }
  char buf[40];
  if (peak) {
    const int16_t px = static_cast<int16_t>(6 + (peakBin * 228) / 128);
    tft.drawFastVLine(px, f.y + 2, 7, DIV_COLOR_AMBER);
    snprintf(buf, sizeof buf, "CH %d", peakBin);
    int16_t lx = px;
    if (lx < 26) lx = 26;
    if (lx > 208) lx = 208;
    textAt(lx, f.y + 11, 1, DIV_COLOR_AMBER, DIV_COLOR_INK, MC_DATUM, buf);
  }
  char fitbuf[40];
  snprintf(buf, sizeof buf, "PEAK %u  CH %d", static_cast<unsigned>(peak), peakBin);
  fit(fitbuf, sizeof fitbuf, buf, 232, 2);
  textAt(6, 202, 2, DIV_COLOR_BONE, DIV_COLOR_BASE, TL_DATUM, fitbuf);

  char st[20];
  const char* run = statusVal("state", st, sizeof st) ? st : "idle";
  snprintf(buf, sizeof buf, "STATE %s%s", run, ni.running ? " (RX)" : "");
  fit(fitbuf, sizeof fitbuf, buf, 232, 1);
  textAt(6, 222, 1, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TL_DATUM, fitbuf);
}

void drawSubghz() {
  const divsvc::SubghzInfo& si = divsvc::subghzInfo();
  char st[20] = "idle";
  statusVal("state", st, sizeof st);
  char buf[48];

  char fitbuf[48];
  textAt(6, 70, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "STATE");
  fit(fitbuf, sizeof fitbuf, st, 228, 2);
  textAt(6, 82, 2, si.ready ? DIV_COLOR_GREEN : DIV_COLOR_AMBER, DIV_COLOR_BASE, TL_DATUM, fitbuf);

  snprintf(buf, sizeof buf, "PULSES %lu", static_cast<unsigned long>(si.pulses));
  fit(fitbuf, sizeof fitbuf, buf, 228, 2);
  textAt(6, 106, 2, DIV_COLOR_BONE, DIV_COLOR_BASE, TL_DATUM, fitbuf);

  snprintf(buf, sizeof buf, "RSSI %d dBm", static_cast<int>(si.rssi));
  fit(fitbuf, sizeof fitbuf, buf, 228, 2);
  textAt(6, 124, 2, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TL_DATUM, fitbuf);

  snprintf(buf, sizeof buf, "READY %s   REPLAY %s", si.ready ? "YES" : "NO",
           si.replaying ? "YES" : "NO");
  fit(fitbuf, sizeof fitbuf, buf, 228, 1);
  textAt(6, 146, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, fitbuf);

  if (s_t->nparams) {
    textAt(6, 158, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "PARAMS");
    for (int i = 0; i < s_t->nparams && i < 2; ++i) drawParamRow(i, 168 + i * 32);
  }
}

void drawIr() {
  const divsvc::IrInfo& ii = divsvc::irInfo();
  char st[20] = "idle";
  statusVal("state", st, sizeof st);
  char buf[48];

  textAt(6, 70, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "LAST DECODED CODE");
  if (ii.valid) {
    fit(buf, sizeof buf, ii.proto[0] ? ii.proto : "-", 228, 2);
    textAt(6, 84, 2, DIV_COLOR_BONE, DIV_COLOR_BASE, TL_DATUM, buf);
    snprintf(buf, sizeof buf, "BITS %u", static_cast<unsigned>(ii.bits));
    textAt(6, 106, 2, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TL_DATUM, buf);
    snprintf(buf, sizeof buf, "0x%08lX", static_cast<unsigned long>(ii.value));
    textAt(6, 126, 2, DIV_COLOR_AMBER, DIV_COLOR_BASE, TL_DATUM, buf);
  } else {
    textAt(6, 84, 2, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "NO CODE");
    textAt(6, 106, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "PRESS RECORD TO ARM RX");
  }
  char fitbuf[48];
  snprintf(buf, sizeof buf, "STATE %s", st);
  fit(fitbuf, sizeof fitbuf, buf, 228, 2);
  textAt(6, 150, 2, DIV_COLOR_BONE, DIV_COLOR_BASE, TL_DATUM, fitbuf);

  textAt(6, 184, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "RECORD -> SAVE NEEDS ARM");
  textAt(6, 196, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "SAVE WRITES /ir/*.bin");
  textAt(6, 208, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "STOP IS ALWAYS ALLOWED");
}

void drawSlider(int16_t y) {
  if (!s_t || s_t->nparams < 1) return;
  const divcore::ParamDef& p = s_t->params[0];
  const int16_t x = 6, w = 228, h = 10;
  tft.fillRect(x, y, w, h, DIV_COLOR_INK);
  tft.drawRect(x, y, w, h, DIV_COLOR_LINE);
  double r = 0;
  if (p.max_v > p.min_v) r = (s_pv[0].num - p.min_v) / (p.max_v - p.min_v);
  if (r < 0) r = 0;
  if (r > 1) r = 1;
  const int16_t fw = static_cast<int16_t>((w - 4) * r);
  if (fw > 0)
    tft.fillRect(x + 1, y + 1, fw, h - 2,
                 (s_focus == 0) ? DIV_COLOR_AMBER : DIV_COLOR_OLIVE);
  tft.fillRect(x + 1 + fw, y + 1, 3, h - 2, DIV_COLOR_BONE);
}

void drawSys() {
  drawParamRow(0, 70);
  drawSlider(104);
  drawParamRow(1, 118);
  drawParamRow(2, 150);

  const divcore::State& st = divcore::state();
  char buf[48];
  snprintf(buf, sizeof buf, "HEAP %uK  MIN %uK",
           static_cast<unsigned>(st.sys.heap_free_b / 1024),
           static_cast<unsigned>(st.sys.heap_min_b / 1024));
  textAt(6, 190, 1, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TL_DATUM, buf);
  snprintf(buf, sizeof buf, "SD %s  BOOT %lus", divrt::sdPresent() ? "OK" : "--",
           static_cast<unsigned long>(divrt::bootMs() / 1000));
  textAt(6, 202, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, buf);
  textAt(6, 220, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "APPLY SENDS ALL 3 PARAMS");
}

void drawContent() {
  tft.fillRect(0, kHeadRuleY + 1, kW, 240 - (kHeadRuleY + 1), DIV_COLOR_BASE);
  switch (s_kind) {
    case Kind::WifiScan: drawWifi(); break;
    case Kind::BleScan: drawBle(); break;
    case Kind::NrfSpectrum: drawNrf(); break;
    case Kind::SubghzReplay: drawSubghz(); break;
    case Kind::IrRecord: drawIr(); break;
    case Kind::SysSettings: drawSys(); break;
    default: drawGeneric(); break;
  }
}

void refreshAll() {
  refreshStatus();
  pollEvents();
}

uint32_t fnv(uint32_t h, const char* s) {
  while (s && *s) {
    h ^= static_cast<uint8_t>(*s++);
    h *= 16777619u;
  }
  return h;
}

uint32_t panelSig() {
  uint32_t h = 2166136261u;
  h = fnv(h, s_status);
  h = fnv(h, s_evLine);
  h = fnv(h, s_msg);
  const divcore::State& st = divcore::state();
  h = fnv(h, st.tool.id);
  h = fnv(h, st.tool.state ? st.tool.state : "");
  h = fnv(h, st.last.kind ? st.last.kind : "");
  h ^= st.last.ms;
  h *= 16777619u;
  h ^= static_cast<uint32_t>(st.tool.armed) << 8;
  h ^= static_cast<uint32_t>(s_armAction & 0xFF) << 16;
  h ^= static_cast<uint32_t>(s_focus) << 20;
  h ^= static_cast<uint32_t>(s_top) << 24;
  h ^= (millis() < s_confAt && s_confAction >= 0) ? 0x5u : 0u;
  h *= 16777619u;
  if (s_kind == Kind::WifiScan) {
    const int n = divsvc::wifiRows();
    h ^= static_cast<uint32_t>(n);
    for (int i = 0; i < n; ++i) {
      const divsvc::ApRow* r = divsvc::wifiRow(i);
      if (!r) break;
      h ^= static_cast<uint32_t>(static_cast<uint16_t>(r->rssi)) << (i & 7);
      h = fnv(h, r->ssid);
      h ^= r->ch;
    }
  } else if (s_kind == Kind::BleScan) {
    const int n = divsvc::bleRows();
    h ^= static_cast<uint32_t>(n);
    for (int i = 0; i < n; ++i) {
      const divsvc::BleRow* r = divsvc::bleRow(i);
      if (!r) break;
      h ^= static_cast<uint32_t>(static_cast<uint16_t>(r->rssi)) << (i & 7);
      h = fnv(h, r->mac);
    }
  } else if (s_kind == Kind::NrfSpectrum) {
    const divsvc::NrfInfo& ni = divsvc::nrfInfo();
    for (int i = 0; i < 128; ++i) h ^= static_cast<uint32_t>(ni.hits[i]) << (i & 7);
    h ^= ni.running;
  } else if (s_kind == Kind::SubghzReplay) {
    const divsvc::SubghzInfo& si = divsvc::subghzInfo();
    h ^= si.pulses;
    h ^= static_cast<uint32_t>(static_cast<uint16_t>(si.rssi)) << 3;
    h ^= (static_cast<uint32_t>(si.ready) << 1) | si.replaying;
  } else if (s_kind == Kind::IrRecord) {
    const divsvc::IrInfo& ii = divsvc::irInfo();
    h ^= ii.value;
    h ^= static_cast<uint32_t>(ii.bits) << 4;
    h ^= ii.valid;
    h = fnv(h, ii.proto);
  } else if (s_kind == Kind::SysSettings) {
    h ^= divrt::sdPresent() ? 0x11u : 0u;
  } else {
    for (int i = 0; i < 8 && i < s_t->nparams; ++i) {
      h = fnv(h, s_pv[i].s);
      h ^= static_cast<uint32_t>(s_pv[i].num * 10.0);
      h ^= static_cast<uint32_t>(s_pv[i].b) << 5;
    }
    h ^= static_cast<uint32_t>(tableCount()) << 9;
  }
  return h;
}

void paintNow() {
  if (!s_active || !s_t) return;
  clampFocus();
  drawStatusRow();
  drawHeader();
  drawContent();
  drawBand();
  drawFooter();
}

// step/activate one row (kind aware); used by keys and by taps
void pressRow(int i, int dir, bool selectRow) {
  const int n = contentRows();
  if (i < 0 || i >= n) return;
  switch (s_kind) {
    case Kind::WifiScan: {
      const divsvc::ApRow* ap = divsvc::wifiRow(i);
      if (!ap) return;
      char buf[48];
      snprintf(buf, sizeof buf, "AP %s %s %d", ap->auth[0] ? ap->auth : "OPEN",
               ap->ch ? "CH" : "", static_cast<int>(ap->ch));
      setMsg(buf, false);
      break;
    }
    case Kind::BleScan: {
      const divsvc::BleRow* b = divsvc::bleRow(i);
      if (!b) return;
      char buf[48];
      snprintf(buf, sizeof buf, "DEV %s %d dBm", b->mac, static_cast<int>(b->rssi));
      setMsg(buf, false);
      break;
    }
    case Kind::SubghzReplay:
    case Kind::SysSettings: {
      if (dir) paramStep(i, dir);
      break;
    }
    case Kind::IrRecord:
    case Kind::NrfSpectrum:
      break;
    default: {
      const int pn = s_t->nparams, an = s_t->nactions, sn = s_t->nstatus;
      if (i < pn) {
        if (dir) paramStep(i, dir);
        else if (selectRow) paramStep(i, 1);
      } else if (i < pn + an) {
        if (selectRow) pressAction(i - pn, false);
      } else if (i < pn + an + sn) {
        const divcore::StatusDef& sd = s_t->status[i - pn - an];
        char v[24];
        if (!statusVal(sd.k, v, sizeof v)) snprintf(v, sizeof v, "-");
        char buf[48];
        snprintf(buf, sizeof buf, "%s = %s", sd.k, v);
        setMsg(buf, false);
      }
      break;
    }
  }
  refreshAll();
  paintNow();
}

void handleKey(char k) {
  if (!s_active || !s_t) return;
  const int total = clampFocus();
  const int n = contentRows();
  const int focusBefore = s_focus;
  switch (k) {
    case 'U':
      if (s_focus > 0) --s_focus;
      break;
    case 'D':
      if (s_focus + 1 < total) ++s_focus;
      break;
    case 'L':
    case 'R': {
      const int dir = (k == 'R') ? 1 : -1;
      if (s_focus < n) {
        if (s_kind == Kind::Generic || s_kind == Kind::SubghzReplay ||
            s_kind == Kind::SysSettings) {
          pressRow(s_focus, dir, false);
          return;
        }
        // table panels: page scroll
        if (n > kListRows) {
          const int maxTop = n - kListRows;
          if (dir > 0) {
            s_top = (s_top + kListRows > maxTop) ? maxTop : s_top + kListRows;
            s_focus = (s_focus + kListRows > n - 1) ? n - 1 : s_focus + kListRows;
          } else {
            s_top = (s_top - kListRows < 0) ? 0 : s_top - kListRows;
            s_focus = (s_focus - kListRows < 0) ? 0 : s_focus - kListRows;
          }
        }
      }
      break;
    }
    default:  // 'S'
      if (s_focus >= n) {
        pressFoot(s_focus - n, true);
        return;
      }
      pressRow(s_focus, 0, true);
      return;
  }
  // Moving off an armed action disarms it: the confirm press must be the very
  // next press on that same button (defence against misfires).
  if (s_focus != focusBefore) s_armAction = -1;
  refreshAll();
  paintNow();
}

int16_t rowYFor(int i) {
  switch (s_kind) {
    case Kind::SubghzReplay: return static_cast<int16_t>(168 + i * 32);
    case Kind::SysSettings:
      if (i == 0) return 70;
      if (i == 1) return 118;
      return 150;
    default: return static_cast<int16_t>(kListY + (i - s_top) * kRowH);
  }
}

int rowAtPoint(int16_t y) {
  const int n = contentRows();
  const bool windowed = (s_kind == Kind::Generic || s_kind == Kind::WifiScan ||
                         s_kind == Kind::BleScan);
  const int first = windowed ? s_top : 0;
  for (int i = first; i < n; ++i) {
    int16_t top = 0;
    int16_t h = 30;
    if (s_kind == Kind::WifiScan || s_kind == Kind::BleScan) {
      top = static_cast<int16_t>(kTableY + (i - s_top) * kTableRowH);
      h = 29;
    } else if (windowed) {
      top = static_cast<int16_t>(kListY + (i - s_top) * kRowH);
    } else {
      top = rowYFor(i);
    }
    if (top > 236) break;
    if (y >= top && y < top + h) return i;
  }
  return -1;
}

void handleTap(int16_t x, int16_t y) {
  if (!s_active || !s_t) return;
  const int n = contentRows();
  for (int i = 0; i < s_nfoot; ++i) {
    if (footRect(i, s_nfoot).hit(x, y)) {
      s_focus = n + i;
      refreshAll();
      paintNow();
      pressFoot(i, true);
      return;
    }
  }
  // sys.settings brightness slider: tap sets the value from the x position
  if (s_kind == Kind::SysSettings && y >= 104 && y < 114) {
    const divcore::ParamDef& p = s_t->params[0];
    double r = static_cast<double>(x - 6) / 228.0;
    if (r < 0) r = 0;
    if (r > 1) r = 1;
    double v = p.min_v + r * (p.max_v - p.min_v);
    if (p.step_v > 0) v = p.min_v + ((v - p.min_v) / p.step_v + 0.5) * p.step_v;
    if (v < p.min_v) v = p.min_v;
    if (v > p.max_v) v = p.max_v;
    s_pv[0].num = v;
    s_focus = 0;
    refreshAll();
    paintNow();
    return;
  }
  const int hit = rowAtPoint(y);
  if (hit >= 0) {
    s_focus = hit;
    pressRow(hit, (x >= 120) ? 1 : -1, true);
  }
}

// Same XPT2046 path the shell uses (verified on V2), TFT_eSPI as fallback.
bool touchDownAt(int& x, int& y) {
  if (readTouchXYDismiss(x, y)) return true;
  uint16_t tx = 0, ty = 0;
  if (tft.getTouch(&tx, &ty, 200)) {
    x = static_cast<int>(tx);
    y = static_cast<int>(ty);
    return true;
  }
  return false;
}

void pollTouch() {
  const uint32_t now = millis();
  int x = 0, y = 0;
  const bool down = touchDownAt(x, y);
  if (down) {
    s_touchUpAt = 0;
    if (!s_touchHeld) {
      s_touchHeld = true;
      s_touchMoved = false;
      s_touchStartY = static_cast<int16_t>(y);
      s_touchLastY = static_cast<int16_t>(y);
      s_touchX = static_cast<int16_t>(x);
      s_touchY = static_cast<int16_t>(y);
    } else if (s_touchStartY >= kListY && s_touchStartY < kListBottom) {
      // vertical drag over the list = scroll by whole rows
      const int dy = static_cast<int>(y) - static_cast<int>(s_touchLastY);
      if (dy >= kRowH - 4 || dy <= -(kRowH - 4)) {
        const int steps = dy / (kRowH - 4);
        const int total = clampFocus();
        const int n = contentRows();
        int nf = s_focus - steps;
        if (nf < 0) nf = 0;
        if (nf > n - 1) nf = (n > 0) ? n - 1 : 0;
        if (nf >= total) nf = total - 1;
        if (nf != s_focus) {
          s_focus = nf;
          s_touchMoved = true;
          s_touchLastY = static_cast<int16_t>(y);
          refreshAll();
          paintNow();
        }
      }
    }
  } else if (s_touchHeld) {
    if (s_touchUpAt == 0) s_touchUpAt = now;
    if (now - s_touchUpAt >= kReleaseStableMs) {
      s_touchHeld = false;
      s_touchUpAt = 0;
      if (!s_touchMoved && now - s_lastKeyAt >= kTouchLockMs) {
        s_lastKeyAt = now;
        handleTap(s_touchX, s_touchY);
      }
    }
  } else {
    s_touchUpAt = 0;
  }
}

}  // namespace

// ── public API ────────────────────────────────────────────────────────────
bool active() { return s_active; }

bool open(int toolIndex) {
  const divcore::ToolDef* t = divcore::toolAt(toolIndex);
  if (!t || t->legacy) return false;
  s_t = t;
  s_tool = toolIndex;
  if (!strcmp(t->id, "wifi.scan")) s_kind = Kind::WifiScan;
  else if (!strcmp(t->id, "ble.scan")) s_kind = Kind::BleScan;
  else if (!strcmp(t->id, "nrf.scanner")) s_kind = Kind::NrfSpectrum;
  else if (!strcmp(t->id, "subghz.replay")) s_kind = Kind::SubghzReplay;
  else if (!strcmp(t->id, "ir.record")) s_kind = Kind::IrRecord;
  else if (!strcmp(t->id, "sys.settings")) s_kind = Kind::SysSettings;
  else s_kind = Kind::Generic;

  s_active = true;
  s_focus = 0;
  s_top = 0;
  s_armAction = -1;
  s_armAt = 0;
  s_confAction = -1;
  s_confAt = 0;
  s_msg[0] = '\0';
  s_msgErr = false;
  s_msgAt = 0;
  s_evLine[0] = '\0';
  s_evCursor = 0;
  // The tap/key that opened the panel was already consumed by the shell: mark
  // the touch as held+already-moved so its release cannot fire the first row.
  s_touchHeld = true;
  s_touchMoved = true;
  s_touchUpAt = 0;
  s_inject = 0;
  s_lastKeyAt = 0;
  initParams();
  buildFooter();
  refreshAll();
  paintNow();
  s_paintAt = millis();
  s_paintForceAt = s_paintAt;
  s_sig = panelSig();
  Serial.printf("[uitool] open %s kind=%u rows=%d foot=%d\n", t->id,
                static_cast<unsigned>(s_kind), contentRows(), s_nfoot);
  return true;
}

void loop() {
  if (!s_active || !s_t) return;
  const uint32_t now = millis();

  // keys: injected edges bypass the debounce window, PCF edges are debounced
  const uint8_t inj = s_inject;
  s_inject = 0;
  const bool up = isButtonPressedEdge(BTN_UP);
  const bool dn = isButtonPressedEdge(BTN_DOWN);
  const bool lf = isButtonPressedEdge(BTN_LEFT);
  const bool rt = isButtonPressedEdge(BTN_RIGHT);
  const bool ok = isButtonPressedEdge(BTN_SELECT);
  if (inj) {
    s_lastKeyAt = now;
    if (inj & (1u << 0)) return handleKey('U');
    if (inj & (1u << 1)) return handleKey('D');
    if (inj & (1u << 2)) return handleKey('L');
    if (inj & (1u << 3)) return handleKey('R');
    if (inj & (1u << 4)) return handleKey('S');
  } else if ((up || dn || lf || rt || ok) && now - s_lastKeyAt >= kKeyDebounceMs) {
    s_lastKeyAt = now;
    if (up) return handleKey('U');
    if (dn) return handleKey('D');
    if (lf) return handleKey('L');
    if (rt) return handleKey('R');
    return handleKey('S');
  }

  pollTouch();
  if (!s_active) return;  // BACK closed the panel from a tap

  if (now - s_paintAt >= kPaintMs) {
    s_paintAt = now;
    refreshAll();
    const uint32_t sig = panelSig();
    if (sig != s_sig || now - s_paintForceAt >= kForcePaintMs) {
      s_sig = sig;
      s_paintForceAt = now;
      paintNow();
    }
  }
}

void close() {
  if (!s_active) return;
  Serial.printf("[uitool] close %s\n", s_t ? s_t->id : "-");
  s_active = false;
  s_t = nullptr;
  s_tool = -1;
  s_kind = Kind::Generic;
  s_nfoot = 0;
  shellReturnFromTool();
}

const char* info() {
  static char buf[96];
  snprintf(buf, sizeof buf, "tool=%s kind=%u focus=%d rows=%d top=%d",
           (s_t && s_t->id) ? s_t->id : "-", static_cast<unsigned>(s_kind), s_focus,
           contentRows(), s_top);
  return buf;
}

void injectKey(char key) {
  switch (key) {
    case 'U': s_inject |= 1u << 0; break;
    case 'D': s_inject |= 1u << 1; break;
    case 'L': s_inject |= 1u << 2; break;
    case 'R': s_inject |= 1u << 3; break;
    case 'S': s_inject |= 1u << 4; break;
    default: break;
  }
}

void injectTap(int16_t x, int16_t y) {
  if (!s_active) return;
  s_touchHeld = false;
  s_touchMoved = false;
  handleTap(x, y);
}

}  // namespace uitool
