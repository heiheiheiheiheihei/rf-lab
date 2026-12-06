// DIV core: portable registry/envelope/state/event logic. No Arduino headers.
#include "div_core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "div_tools.h"

namespace divcore {

namespace {
const char* const kCapNames[] = {
    "display", "touch", "pcf", "i2c", "sd", "ir", "led", "cc1101",
    "nrf24", "wifi", "ble", "http", "sse", "serial", "gps", "rfid",
    "battery"};
constexpr int kCapCount = static_cast<int>(sizeof(kCapNames) / sizeof(kCapNames[0]));

uint32_t g_seq = 1;

constexpr int kEventRing = 32;
Event g_ring[kEventRing];
int g_head = 0;      // next write slot
int g_count = 0;

State g_state;

}  // namespace

// ── registry ────────────────────────────────────────────────────────────────
int toolCount() { return DIV_TOOL_COUNT; }
const ToolDef* toolAt(int i) {
  if (i < 0 || i >= DIV_TOOL_COUNT) return nullptr;
  return &DIV_TOOLS[i];
}
const ToolDef* findTool(const char* id) {
  for (int i = 0; i < DIV_TOOL_COUNT; ++i)
    if (strcmp(DIV_TOOLS[i].id, id) == 0) return &DIV_TOOLS[i];
  return nullptr;
}
const ActionDef* findAction(const ToolDef& t, const char* k) {
  for (int i = 0; i < t.nactions; ++i)
    if (strcmp(t.actions[i].k, k) == 0) return &t.actions[i];
  return nullptr;
}

uint32_t capBit(const char* name) {
  for (int i = 0; i < kCapCount; ++i)
    if (strcmp(kCapNames[i], name) == 0) return 1u << i;
  return 0;
}

Gate gateOf(const ToolDef& t, uint32_t caps) {
  return (t.caps & ~caps) ? GATE_CAP_MISSING : GATE_OK;
}
const char* gateName(Gate g) {
  switch (g) {
    case GATE_OK: return "ok";
    case GATE_CAP_MISSING: return "cap_missing";
    default: return "busy";
  }
}

const char* codeName(uint16_t code) {
  switch (code) {
    case OK: return "OK";
    case BAD_JSON: return "BAD_JSON";
    case BAD_VERSION: return "BAD_VERSION";
    case UNKNOWN_TOOL: return "UNKNOWN_TOOL";
    case UNKNOWN_ACTION: return "UNKNOWN_ACTION";
    case BAD_PARAM: return "BAD_PARAM";
    case CAP_MISSING: return "CAP_MISSING";
    case BUSY: return "BUSY";
    case NOT_ARMED: return "NOT_ARMED";
    case DANGER_CONFIRM: return "DANGER_CONFIRM";
    case TIMEOUT: return "TIMEOUT";
    case QUEUE_FULL: return "QUEUE_FULL";
    case AUTH_REQUIRED: return "AUTH_REQUIRED";
    case PIN_WRONG: return "PIN_WRONG";
    case OTA_TARGET: return "OTA_TARGET";
    case HW_FAULT: return "HW_FAULT";
    case UNSUPPORTED: return "UNSUPPORTED";
    case RATE_LIMIT: return "RATE_LIMIT";
    case LINK_LOST: return "LINK_LOST";
    default: return "UNKNOWN";
  }
}

uint32_t nextSeq() {
  const uint32_t s = g_seq++;
  if (g_seq == 0) g_seq = 1;
  return s;
}
uint32_t lastSeq() { return g_seq ? g_seq - 1 : 0; }

State& state() { return g_state; }

// ── JSON writer ─────────────────────────────────────────────────────────────
void Json::raw(const char* s) {
  while (*s) ch(*s++);
}
void Json::ch(char c) {
  if (len + 1 >= cap) {
    ok = false;
    return;
  }
  buf[len++] = c;
}
void Json::str(const char* s) {
  ch('"');
  if (s) {
    for (size_t i = 0; s[i] && i < 255; ++i) {
      const char c = s[i];
      if (c == '"' || c == '\\') {
        ch('\\');
        ch(c);
      } else if (c == '\n') {
        raw("\\n");
      } else if (c == '\r') {
        raw("\\r");
      } else if (c == '\t') {
        raw("\\t");
      } else if (static_cast<unsigned char>(c) < 0x20) {
        char tmp[8];
        snprintf(tmp, sizeof tmp, "\\u%04x", static_cast<unsigned>(c));
        raw(tmp);
      } else {
        ch(c);
      }
    }
  }
  ch('"');
}
void Json::num(long long v) {
  char tmp[24];
  snprintf(tmp, sizeof tmp, "%lld", v);
  raw(tmp);
}
void Json::unum(unsigned long long v) {
  char tmp[24];
  snprintf(tmp, sizeof tmp, "%llu", v);
  raw(tmp);
}
void Json::dbl(double v, uint8_t decimals) {
  char tmp[32];
  if (decimals == 0)
    snprintf(tmp, sizeof tmp, "%lld", static_cast<long long>(v));
  else
    snprintf(tmp, sizeof tmp, "%.*f", static_cast<int>(decimals), v);
  raw(tmp);
}

// ── state ───────────────────────────────────────────────────────────────────
size_t stateJson(Json& j, const State& s) {
  j.raw("{\"t\":\"state\",\"v\":1,\"seq\":");
  j.unum(nextSeq());
  j.raw(",\"data\":{");
  j.raw("\"uptime_ms\":"); j.unum(s.uptime_ms);
  j.raw(",\"target\":\"div\",\"board\":\"esp32-div-v2\"");
  j.raw(",\"net\":{\"mode\":"); j.str(s.net.mode ? s.net.mode : "off");
  j.raw(",\"ap_on\":"); j.unum(s.net.ap_on);
  j.raw(",\"has_creds\":"); j.unum(s.net.has_creds);
  j.raw(",\"ap_ssid\":"); j.str(s.net.ap_ssid);
  j.raw(",\"ap_ip\":"); j.str(s.net.ap_ip);
  j.raw(",\"sta_connected\":"); j.unum(s.net.sta_connected);
  j.raw(",\"sta_ip\":"); j.str(s.net.sta_ip);
  j.raw(",\"rssi\":"); j.num(s.net.rssi);
  j.raw("},\"ble\":{\"on\":"); j.unum(s.ble.on);
  j.raw(",\"conn\":"); j.unum(s.ble.conn);
  j.raw(",\"name\":"); j.str(s.ble.name);
  j.raw(",\"pin_set\":"); j.unum(s.ble.pin_set);
  j.raw("},\"sys\":{\"heap_free_b\":"); j.unum(s.sys.heap_free_b);
  j.raw(",\"heap_min_b\":"); j.unum(s.sys.heap_min_b);
  j.raw(",\"heap_max_block_b\":"); j.unum(s.sys.heap_max_block_b);
  j.raw(",\"psram_b\":"); j.unum(s.sys.psram_b);
  j.raw(",\"sd_mounted\":"); j.unum(s.sys.sd_mounted);
  j.raw(",\"sd_mount_hz\":"); j.unum(s.sys.sd_mount_hz);
  j.raw(",\"boot_ms\":"); j.unum(s.sys.boot_ms);
  j.raw("},\"rf\":{\"groups\":[");
  {
    bool first = true;
    const char* p = s.rf.groups;
    while (p && *p) {
      const char* c = strchr(p, ',');
      const size_t n = c ? static_cast<size_t>(c - p) : strlen(p);
      if (!first) j.ch(',');
      first = false;
      j.ch('"');
      for (size_t i = 0; i < n; ++i) j.ch(p[i]);
      j.ch('"');
      p = c ? c + 1 : nullptr;
    }
  }
  j.raw("],\"busy\":"); j.unum(s.rf.busy);
  j.raw(",\"owner\":"); j.str(s.rf.owner);
  j.raw("},\"tool\":{\"id\":"); j.str(s.tool.id);
  j.raw(",\"state\":"); j.str(s.tool.state ? s.tool.state : "idle");
  j.raw(",\"armed\":"); j.unum(s.tool.armed);
  j.raw(",\"progress\":"); j.unum(s.tool.progress);
  j.raw(",\"elapsed_ms\":"); j.unum(s.tool.elapsed_ms);
  j.raw("},\"counters\":{\"event_drop\":"); j.unum(s.counters.event_drop);
  j.raw(",\"conn_drop\":"); j.unum(s.counters.conn_drop);
  j.raw(",\"cmd_reject\":"); j.unum(s.counters.cmd_reject);
  j.raw("},\"last\":{\"kind\":"); j.str(s.last.kind ? s.last.kind : "");
  j.raw(",\"tool\":"); j.str(s.last.tool);
  j.raw(",\"ms\":"); j.unum(s.last.ms);
  j.raw("}}}");
  j.size();
  return j.len;
}

// ── caps ────────────────────────────────────────────────────────────────────
size_t capsJson(Json& j, uint32_t caps, const HelloInfo& h, const State& s) {
  j.raw("{\"ver\":1,\"measured\":"); j.str(h.caps_measured ? h.caps_measured : "2026-12-05");
  j.raw(",\"list\":[");
  bool first = true;
  for (int i = 0; i < kCapCount; ++i) {
    if (!(caps & (1u << i))) continue;
    if (!first) j.ch(',');
    first = false;
    j.str(kCapNames[i]);
  }
  j.raw("],\"target\":\"div\",\"board\":{\"id\":\"esp32-div-v2\",\"mcu\":\"esp32-s3\","
        "\"flash_mb\":16,\"psram_b\":0,\"mac\":\"80:45:6B:43:C1:E4\"}");
  j.raw(",\"display\":{\"driver\":\"ili9341\",\"w\":240,\"h\":320,\"orientation\":\"portrait\","
        "\"bpp\":16,\"bus\":\"hspi\",\"spi_hz\":27000000,\"bl_gpio\":7}");
  j.raw(",\"touch\":{\"driver\":\"xpt2046\",\"cs\":18,\"bus\":\"hspi\",\"multi\":0,\"irq\":0,"
        "\"cal\":[276,3523,217,3467,6],\"cal_src\":\"evidence-2026-12-05-1.10\","
        "\"err_px\":4,\"drift_px\":3,\"raw\":[150,3839,248,3629]}");
  j.raw(",\"pcf\":{\"addr\":\"0x20\",\"sda\":8,\"scl\":9,"
        "\"keys\":[\"LEFT\",\"RIGHT\",\"DOWN\",\"SELECT\",\"UP\"],"
        "\"mask\":{\"idle\":\"0xFF\",\"LEFT\":\"0xF7\",\"RIGHT\":\"0xEF\",\"DOWN\":\"0xDF\","
        "\"SELECT\":\"0xBF\",\"UP\":\"0x7F\"},\"active_low\":1,\"verified_presses\":20}");
  j.raw(",\"i2c\":{\"sda\":8,\"scl\":9,\"present\":[\"0x20:pcf8574\",\"0x75:ip5306\"],\"absent\":[\"0x55\"]}");
  j.raw(",\"sd\":{\"present\":"); j.unum(s.sys.sd_mounted);
  j.raw(",\"cs\":10,\"cd\":38,\"mount_hz\":"); j.unum(s.sys.sd_mount_hz);
  j.raw(",\"ok_hz\":[1000000],\"fail_hz\":[4000000],\"card_type\":3,\"hotplug\":1}");
  j.raw(",\"battery\":{\"present\":0,\"verified\":0,\"state\":\"unsupported\",\"reason\":\"no-cell\","
        "\"source\":\"ip5306@0x75\",\"voltage_v\":null,\"ui\":0}");
  j.raw(",\"ir\":{\"present\":1,\"verified\":1,\"rx\":21,\"tx\":14,\"rx_protocols\":[\"NEC\"],\"tx_verified\":1}");
  j.raw(",\"led\":{\"present\":1,\"ws2812_gpio\":1,\"rgb_verified\":1,\"backlight_gpio\":7,\"backlight_pwm\":1}");
  j.raw(",\"cc1101\":{\"present\":1,\"verified\":1,\"cs\":5,\"gdo0\":6,\"gdo2\":3,\"bus\":\"hspi\","
        "\"version\":\"0x14\",\"freqs_hz\":[315000000,433920000],\"tx_verified\":1,\"rx_verified\":1,"
        "\"rx_rssi_dbm\":-96.5}");
  j.raw(",\"nrf24\":["
        "{\"id\":1,\"ce\":15,\"csn\":4,\"present\":1,\"verified\":1,\"tx\":\"ok\",\"rx\":\"ok\",\"tx_ok\":100,\"tx_tries\":100},"
        "{\"id\":2,\"ce\":47,\"csn\":48,\"present\":1,\"verified\":1,\"tx\":\"weak\",\"rx\":\"ok\",\"tx_ok\":4,\"tx_tries\":100},"
        "{\"id\":3,\"ce\":14,\"csn\":21,\"present\":1,\"verified\":1,\"tx\":\"ok\",\"rx\":\"ok\",\"tx_ok\":100,\"tx_tries\":100}]");
  j.raw(",\"gps\":{\"present\":0,\"verified\":0,\"pins\":\"unverified\",\"rx\":null,\"tx\":null,"
        "\"reason\":\"no-module-evidence; docs say 47/48, source V2 default 5/6\"}");
  j.raw(",\"rfid\":{\"present\":0,\"verified\":0,\"reason\":\"not-in-official-shield\"}");
  j.raw(",\"heap\":{\"at\":\"live\",\"free_b\":"); j.unum(s.sys.heap_free_b);
  j.raw(",\"min_b\":"); j.unum(s.sys.heap_min_b);
  j.raw(",\"max_block_b\":"); j.unum(s.sys.heap_max_block_b);
  j.raw(",\"boot_ms\":"); j.unum(s.sys.boot_ms);
  j.raw("},\"psram\":{\"present\":0,\"size_b\":0}");
  j.raw(",\"transport\":{\"http\":{\"present\":1,\"scheme\":\"http\",\"auth\":0},"
        "\"sse\":{\"present\":1,\"max_conn\":2,\"ping_ms\":10000},"
        "\"ble\":{\"present\":1,\"max_conn\":1,\"mtu\":247,\"pin\":1},"
        "\"serial\":{\"present\":1,\"baud\":115200}}");
  j.raw(",\"excl\":{\"spi\":[\"cc1101\",\"nrf24\",\"sd\"],\"ir\":[\"ir\",\"nrf24#3\"],"
        "\"gps\":[\"gps\",\"nrf24#2?\"],\"radio\":[\"wifi\",\"ble\"]}}");
  j.size();
  return j.len;
}

// ── descriptors ─────────────────────────────────────────────────────────────
namespace {

void paramJson(Json& j, const ParamDef& p) {
  j.raw("{\"k\":"); j.str(p.k);
  j.raw(",\"t\":"); j.str(p.t);
  if (p.t[0] == 'e' && p.t[1] == 'n') {
    j.raw(",\"v\":[");
    bool first = true;
    const char* s = p.v;
    while (s && *s) {
      const char* c = strchr(s, ',');
      const size_t n = c ? static_cast<size_t>(c - s) : strlen(s);
      if (!first) j.ch(',');
      first = false;
      bool numeric = n > 0;
      for (size_t i = 0; i < n; ++i)
        if (!((s[i] >= '0' && s[i] <= '9') || s[i] == '-' || s[i] == '.')) numeric = false;
      if (numeric) {
        char tmp[24];
        const size_t m = n < sizeof tmp - 1 ? n : sizeof tmp - 1;
        memcpy(tmp, s, m);
        tmp[m] = '\0';
        j.raw(tmp);
      } else {
        j.ch('"');
        for (size_t i = 0; i < n; ++i) j.ch(s[i]);
        j.ch('"');
      }
      s = c ? c + 1 : nullptr;
    }
    j.ch(']');
    if (p.def_s && p.def_s[0]) {
      j.raw(",\"d\":");
      bool numeric = true;
      for (const char* q = p.def_s; *q; ++q)
        if (!((*q >= '0' && *q <= '9') || *q == '-' || *q == '.')) numeric = false;
      if (numeric) j.raw(p.def_s); else j.str(p.def_s);
    }
  } else if (p.t[0] == 'r' && p.t[1] == 'a') {
    j.raw(",\"min\":"); j.dbl(p.min_v, 2);
    j.raw(",\"max\":"); j.dbl(p.max_v, 2);
    j.raw(",\"step\":"); j.dbl(p.step_v, 2);
    j.raw(",\"d\":"); j.dbl(p.def_v, 2);
  } else if (p.t[0] == 'b') {
    j.raw(",\"d\":"); j.unum(static_cast<unsigned>(p.def_v));
  } else if (p.t[0] == 't') {
    j.raw(",\"maxlen\":"); j.unum(p.maxlen);
    if (p.def_s && p.def_s[0]) { j.raw(",\"d\":"); j.str(p.def_s); }
  } else if (p.t[0] == 'r') {
    j.raw(",\"kind\":"); j.str(p.kind);
    if (p.def_s && p.def_s[0]) { j.raw(",\"d\":"); j.str(p.def_s); }
  }
  if (p.req) j.raw(",\"req\":1");
  if (p.unit && p.unit[0]) { j.raw(",\"unit\":"); j.str(p.unit); }
  j.ch('}');
}

void actionJson(Json& j, const ActionDef& a) {
  j.raw("{\"k\":"); j.str(a.k);
  j.raw(",\"danger\":"); j.unum(a.danger);
  j.raw(",\"arm\":"); j.unum(a.arm);
  j.raw(",\"confirm\":"); j.unum(a.confirm);
  if (a.stop) j.raw(",\"stop\":1");
  if (a.result) j.raw(",\"result\":\"none\"");
  if (a.timeout_ms != 30000) { j.raw(",\"timeout_ms\":"); j.unum(a.timeout_ms); }
  j.ch('}');
}

void statusJson(Json& j, const StatusDef& s) {
  j.raw("{\"k\":"); j.str(s.k);
  j.raw(",\"t\":"); j.str(s.t);
  if (s.t[0] == 'e' && s.v && s.v[0]) {
    j.raw(",\"v\":[");
    bool first = true;
    const char* p = s.v;
    while (p && *p) {
      const char* c = strchr(p, ',');
      const size_t n = c ? static_cast<size_t>(c - p) : strlen(p);
      if (!first) j.ch(',');
      first = false;
      j.ch('"');
      for (size_t i = 0; i < n; ++i) j.ch(p[i]);
      j.ch('"');
      p = c ? c + 1 : nullptr;
    }
    j.ch(']');
  }
  if (s.unit && s.unit[0]) { j.raw(",\"unit\":"); j.str(s.unit); }
  j.ch('}');
}

void streamJson(Json& j, const StreamDef& st) {
  j.raw("{\"k\":"); j.str(st.k);
  j.raw(",\"max\":"); j.unum(st.max);
  if (st.k[0] == 't' && st.nfields) {
    j.raw(",\"fields\":[");
    for (int i = 0; i < st.nfields; ++i) {
      if (i) j.ch(',');
      j.raw("{\"k\":"); j.str(st.fields[i].k);
      j.raw(",\"t\":"); j.str(st.fields[i].t);
      j.ch('}');
    }
    j.ch(']');
  }
  j.ch('}');
}

void descriptorJson(Json& j, const ToolDef& t, int withGate, uint32_t caps) {
  j.raw("{\"id\":"); j.str(t.id);
  j.raw(",\"name\":"); j.str(t.name);
  j.raw(",\"cat\":"); j.str(t.cat);
  j.raw(",\"caps\":[");
  bool first = true;
  for (int i = 0; i < kCapCount; ++i) {
    if (!(t.caps & (1u << i))) continue;
    if (!first) j.ch(',');
    first = false;
    j.str(kCapNames[i]);
  }
  j.raw("],\"actions\":[");
  for (int i = 0; i < t.nactions; ++i) {
    if (i) j.ch(',');
    actionJson(j, t.actions[i]);
  }
  j.ch(']');
  if (t.nparams) {
    j.raw(",\"params\":[");
    for (int i = 0; i < t.nparams; ++i) {
      if (i) j.ch(',');
      paramJson(j, t.params[i]);
    }
    j.ch(']');
  }
  if (t.nstatus) {
    j.raw(",\"status\":[");
    for (int i = 0; i < t.nstatus; ++i) {
      if (i) j.ch(',');
      statusJson(j, t.status[i]);
    }
    j.ch(']');
  }
  if (t.stream) { j.raw(",\"stream\":"); streamJson(j, *t.stream); }
  j.raw(",\"limits\":{\"max_hz\":"); j.dbl(t.limits.max_hz, 0);
  j.raw(",\"buf\":"); j.unum(t.limits.buf);
  j.raw(",\"timeout_ms\":"); j.unum(t.limits.timeout_ms);
  j.ch('}');
  j.raw(",\"danger\":"); j.unum(t.danger);
  j.raw(",\"phone_only\":"); j.unum(t.phone_only);
  j.raw(",\"legacy\":"); j.unum(t.legacy);
  if (withGate) {
    j.raw(",\"gate\":"); j.str(gateName(gateOf(t, caps)));
  }
  j.ch('}');
}

}  // namespace

size_t toolsJson(Json& j, uint32_t caps, uint8_t withGate) {
  j.raw("{\"t\":\"tools\",\"v\":1,\"seq\":"); j.unum(nextSeq());
  j.raw(",\"items\":[");
  for (int i = 0; i < DIV_TOOL_COUNT; ++i) {
    if (i) j.ch(',');
    descriptorJson(j, DIV_TOOLS[i], withGate, caps);
  }
  j.raw("]}");
  j.size();
  return j.len;
}

size_t toolJsonAt(Json& j, int idx, uint32_t caps, uint8_t withGate) {
  const ToolDef* t = toolAt(idx);
  if (!t) {
    j.size();
    return j.len;
  }
  descriptorJson(j, *t, withGate, caps);
  j.size();
  return j.len;
}

size_t helloHeadJson(Json& j, const HelloInfo& h) {
  j.raw("{\"t\":\"hello\",\"v\":1,\"seq\":"); j.unum(nextSeq());
  j.raw(",\"fw\":"); j.str(h.fw);
  j.raw(",\"build\":"); j.str(h.build);
  j.raw(",\"ui\":"); j.str(h.ui);
  j.raw(",\"proto\":1,\"target\":"); j.str(h.target);
  j.raw(",\"board\":"); j.str(h.board);
  j.raw(",\"caps\":");
  capsJson(j, h.caps, h, state());
  j.raw(",\"tools_meta\":{\"n\":"); j.unum(DIV_TOOL_COUNT);
  j.raw(",\"ver\":1,\"hash\":\"v1\"}");
  j.raw(",\"tools\":[");
  j.size();
  return j.len;
}

size_t helloToolJson(Json& j, const ToolDef& t, const HelloInfo& h, bool comma) {
  if (comma) j.ch(',');
  j.raw("{\"id\":"); j.str(t.id);
  j.raw(",\"name\":"); j.str(t.name);
  j.raw(",\"cat\":"); j.str(t.cat);
  j.raw(",\"caps\":[");
  bool first = true;
  for (int c = 0; c < kCapCount; ++c) {
    if (!(t.caps & (1u << c))) continue;
    if (!first) j.ch(',');
    first = false;
    j.str(kCapNames[c]);
  }
  j.raw("],\"actions\":[");
  for (int a = 0; a < t.nactions; ++a) {
    if (a) j.ch(',');
    j.raw("{\"k\":"); j.str(t.actions[a].k);
    j.raw(",\"danger\":"); j.unum(t.actions[a].danger);
    j.raw(",\"arm\":"); j.unum(t.actions[a].arm);
    j.raw(",\"confirm\":"); j.unum(t.actions[a].confirm);
    j.ch('}');
  }
  j.raw("],\"danger\":"); j.unum(t.danger);
  j.raw(",\"phone_only\":"); j.unum(t.phone_only);
  j.raw(",\"legacy\":"); j.unum(t.legacy);
  j.raw(",\"gate\":"); j.str(gateName(gateOf(t, h.caps)));
  j.ch('}');
  j.size();
  return j.len;
}

size_t helloTailJson(Json& j, const HelloInfo& h) {
  j.raw("],\"limits\":{\"state_hz\":5,\"event_hz\":20,\"log_hz\":10,\"event_ring\":32,"
        "\"cmd_ack_ms\":300,\"cmd_timeout_ms\":30000,\"queue\":8,\"line_max\":512,"
        "\"arm_ttl_ms\":60000,\"link_stop_ms\":30000,\"heap_floor_b\":65536}");
  j.raw(",\"pin_required\":"); j.unum(h.pin_required);
  j.raw(",\"auth\":"); j.unum(h.auth);
  j.ch('}');
  j.size();
  return j.len;
}

size_t helloJson(Json& j, const HelloInfo& h) {
  helloHeadJson(j, h);
  for (int i = 0; i < DIV_TOOL_COUNT; ++i)
    helloToolJson(j, DIV_TOOLS[i], h, i > 0);
  helloTailJson(j, h);
  j.size();
  return j.len;
}

// ── events ──────────────────────────────────────────────────────────────────
void eventPush(const Event& in) {
  Event e = in;
  e.seq = nextSeq();
  g_ring[g_head] = e;
  g_head = (g_head + 1) % kEventRing;
  if (g_count < kEventRing) ++g_count; else ++g_state.counters.event_drop;
  g_state.last.kind = e.kind;
  strncpy(g_state.last.tool, e.tool, sizeof g_state.last.tool - 1);
  g_state.last.tool[sizeof g_state.last.tool - 1] = '\0';
  g_state.last.ms = e.ms;
}

size_t eventJson(Json& j, const Event& e) {
  j.raw("{\"t\":\"event\",\"v\":1,\"seq\":"); j.unum(e.seq);
  j.raw(",\"kind\":"); j.str(e.kind);
  j.raw(",\"cseq\":"); j.unum(e.cseq);
  j.raw(",\"tool\":"); j.str(e.tool);
  j.raw(",\"action\":"); j.str(e.action);
  j.raw(",\"ok\":"); j.unum(e.ok);
  j.raw(",\"code\":"); j.unum(e.code);
  j.raw(",\"ms\":"); j.unum(e.ms);
  j.raw(",\"line\":"); j.str(e.line);
  j.raw(",\"data\":");
  j.raw(e.data[0] ? e.data : "{}");
  j.ch('}');
  j.size();
  return j.len;
}

int eventsCount() { return g_count; }

const Event* eventsAt(int index) {
  if (index < 0 || index >= g_count) return nullptr;
  const int start = (g_count < kEventRing) ? 0 : g_head;
  return &g_ring[(start + index) % kEventRing];
}

uint32_t eventsCursor() {
  return g_count ? g_ring[(g_head + kEventRing - 1) % kEventRing].seq : 0;
}

size_t eventsJson(Json& j, uint32_t since, uint8_t* too_old) {
  if (too_old) *too_old = 0;
  j.raw("{\"t\":\"events\",\"v\":1,\"seq\":"); j.unum(nextSeq());
  j.raw(",\"items\":[");
  const int start = (g_count < kEventRing) ? 0 : g_head;
  int emitted = 0;
  for (int k = 0; k < g_count; ++k) {
    const int idx = (start + k) % kEventRing;
    if (since && g_ring[idx].seq <= since) continue;
    if (emitted) j.ch(',');
    eventJson(j, g_ring[idx]);
    ++emitted;
  }
  j.raw("],\"cursor\":");
  j.unum(g_count ? g_ring[(g_head + kEventRing - 1) % kEventRing].seq : 0);
  if (since && g_count == kEventRing && g_ring[start].seq > since + 1) {
    if (too_old) *too_old = 1;
    j.raw(",\"since_too_old\":1");
  }
  j.ch('}');
  j.size();
  return j.len;
}

// ── command parsing ─────────────────────────────────────────────────────────
namespace {

struct Scan {
  const char* p;
  const char* end;
  void ws() {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
  }
  bool eat(char c) {
    ws();
    if (p < end && *p == c) { ++p; return true; }
    return false;
  }
  bool str(char* out, size_t n) {
    ws();
    if (p >= end || *p != '"') return false;
    ++p;
    size_t o = 0;
    while (p < end && *p != '"') {
      char c = *p++;
      if (c == '\\' && p < end) {
        char e = *p++;
        switch (e) {
          case 'n': c = '\n'; break;
          case 'r': c = '\r'; break;
          case 't': c = '\t'; break;
          case 'u': {
            for (int i = 0; i < 4 && p < end; ++i) ++p;
            c = '?';
            break;
          }
          default: c = e;
        }
      }
      if (o + 1 < n) out[o++] = c;
    }
    if (p < end) ++p;  // closing quote
    if (n) out[o < n ? o : n - 1] = '\0';
    return true;
  }
  bool number(double* out) {
    ws();
    const char* s = p;
    char* e = nullptr;
    double v = strtod(p, &e);
    if (e == p) return false;
    p = e;
    if (out) *out = v;
    (void)s;
    return true;
  }
  bool boolean(uint8_t* out) {
    ws();
    if (end - p >= 4 && strncmp(p, "true", 4) == 0) { *out = 1; p += 4; return true; }
    if (end - p >= 5 && strncmp(p, "false", 5) == 0) { *out = 0; p += 5; return true; }
    double d = 0;
    if (number(&d)) { *out = d != 0; return true; }
    return false;
  }
  bool skip() {
    ws();
    if (p >= end) return false;
    if (*p == '"') {
      char tmp[2];
      return str(tmp, sizeof tmp);
    }
    if (*p == '{' || *p == '[') {
      const char open = *p, close = (*p == '{') ? '}' : ']';
      int depth = 0;
      while (p < end) {
        if (*p == '"') { char t[2]; str(t, sizeof t); continue; }
        if (*p == open) ++depth;
        if (*p == close) {
          --depth;
          ++p;
          if (depth == 0) return true;
          continue;
        }
        ++p;
      }
      return false;
    }
    if (number(nullptr)) return true;
    if (end - p >= 4 && strncmp(p, "null", 4) == 0) { p += 4; return true; }
    return false;
  }
};

}  // namespace

uint16_t parseCmd(const char* json, CmdIn* out, char* why, size_t whyLen) {
  if (!json || !out) return BAD_JSON;
  memset(out, 0, sizeof *out);
  if (why && whyLen) why[0] = '\0';
  Scan s{json, json + strlen(json)};
  if (!s.eat('{')) return BAD_JSON;
  char key[24];
  bool closed = false;
  while (true) {
    s.ws();
    if (s.p < s.end && *s.p == '}') { ++s.p; closed = true; break; }
    if (!s.str(key, sizeof key)) return BAD_JSON;
    if (!s.eat(':')) return BAD_JSON;
    if (strcmp(key, "t") == 0) {
      char t[8];
      if (!s.str(t, sizeof t)) return BAD_JSON;
      if (strcmp(t, "cmd") != 0) return BAD_JSON;
    } else if (strcmp(key, "v") == 0) {
      double d = 0;
      if (!s.number(&d)) return BAD_JSON;
      out->has_v = 1;
      out->v = static_cast<uint32_t>(d);
    } else if (strcmp(key, "cseq") == 0) {
      double d = 0;
      if (!s.number(&d)) return BAD_JSON;
      out->cseq = static_cast<uint32_t>(d);
    } else if (strcmp(key, "tool") == 0) {
      if (!s.str(out->tool, sizeof out->tool)) return BAD_JSON;
    } else if (strcmp(key, "action") == 0) {
      if (!s.str(out->action, sizeof out->action)) return BAD_JSON;
    } else if (strcmp(key, "arm") == 0) {
      if (!s.boolean(&out->arm)) return BAD_JSON;
    } else if (strcmp(key, "confirm") == 0) {
      if (!s.str(out->confirm, sizeof out->confirm)) return BAD_JSON;
      out->has_confirm = 1;
    } else if (strcmp(key, "params") == 0) {
      if (!s.eat('{')) return BAD_JSON;
      while (true) {
        s.ws();
        if (s.p < s.end && *s.p == '}') { ++s.p; break; }
        char pk[16];
        if (!s.str(pk, sizeof pk)) return BAD_JSON;
        if (!s.eat(':')) return BAD_JSON;
        if (out->nparams >= 8) return BAD_JSON;
        ParamVal& pv = out->params[out->nparams];
        memset(&pv, 0, sizeof pv);
        strncpy(pv.k, pk, sizeof pv.k - 1);
        s.ws();
        if (s.p < s.end && *s.p == '"') {
          pv.is_str = 1;
          if (!s.str(pv.s, sizeof pv.s)) return BAD_JSON;
        } else if (s.p < s.end && (*s.p == 't' || *s.p == 'f')) {
          pv.is_bool = 1;
          if (!s.boolean(&pv.b)) return BAD_JSON;
        } else {
          pv.is_num = 1;
          if (!s.number(&pv.num)) return BAD_JSON;
        }
        ++out->nparams;
        s.ws();
        if (s.p < s.end && *s.p == ',') { ++s.p; continue; }
        if (s.p < s.end && *s.p == '}') { ++s.p; break; }
        return BAD_JSON;
      }
    } else if (!s.skip()) {
      return BAD_JSON;
    }
    s.ws();
    if (s.p < s.end && *s.p == ',') { ++s.p; continue; }
    if (s.p < s.end && *s.p == '}') { ++s.p; closed = true; break; }
    return BAD_JSON;
  }
  if (!closed) return BAD_JSON;
  if (!out->cseq || !out->tool[0] || !out->action[0]) {
    if (why && whyLen) snprintf(why, whyLen, "missing field");
    return BAD_JSON;
  }
  if (out->has_v && out->v != 1) {
    if (why && whyLen) snprintf(why, whyLen, "v");
    return BAD_VERSION;
  }
  return OK;
}

namespace {
bool paramOk(const ParamDef& p, const ParamVal& v, const char** what) {
  if (p.t[0] == 'e' && p.t[1] == 'n') {
    char tmp[64] = {0};
    if (v.is_str) {
      strncpy(tmp, v.s, sizeof tmp - 1);
    } else if (v.is_num) {
      snprintf(tmp, sizeof tmp, "%g", v.num);
    } else if (v.is_bool) {
      snprintf(tmp, sizeof tmp, "%u", v.b);
    }
    const char* s = p.v;
    while (s && *s) {
      const char* c = strchr(s, ',');
      const size_t n = c ? static_cast<size_t>(c - s) : strlen(s);
      if (strlen(tmp) == n && strncmp(s, tmp, n) == 0) return true;
      s = c ? c + 1 : nullptr;
    }
    *what = p.k;
    return false;
  }
  if (p.t[0] == 'r' && p.t[1] == 'a') {
    if (!v.is_num) { *what = p.k; return false; }
    if (v.num < p.min_v || v.num > p.max_v) { *what = p.k; return false; }
    return true;
  }
  if (p.t[0] == 'b') {
    if (v.is_bool) return true;
    if (v.is_num && (v.num == 0 || v.num == 1)) return true;
    *what = p.k;
    return false;
  }
  if (p.t[0] == 't') {
    if (!v.is_str) { *what = p.k; return false; }
    if (strlen(v.s) > p.maxlen) { *what = p.k; return false; }
    return true;
  }
  if (p.t[0] == 'r') {  // ref
    if (!v.is_str) { *what = p.k; return false; }
    return true;
  }
  *what = p.k;
  return false;
}
}  // namespace

uint16_t validateCmd(const CmdIn& c, uint32_t caps, const char** what, char* why,
                     size_t whyLen) {
  if (what) *what = nullptr;
  if (why && whyLen) why[0] = '\0';
  const ToolDef* t = findTool(c.tool);
  if (!t) {
    if (what) *what = c.tool;
    if (why && whyLen) snprintf(why, whyLen, "tool");
    return UNKNOWN_TOOL;
  }
  const ActionDef* a = findAction(*t, c.action);
  if (!a) {
    if (what) *what = c.action;
    if (why && whyLen) snprintf(why, whyLen, "action");
    return UNKNOWN_ACTION;
  }
  if (t->caps & ~caps) {
    if (what) *what = t->id;
    if (why && whyLen) snprintf(why, whyLen, "cap");
    return CAP_MISSING;
  }
  if (a->arm && !c.arm) {
    if (why && whyLen) snprintf(why, whyLen, "arm");
    return NOT_ARMED;
  }
  if (a->confirm && (!c.has_confirm || strcmp(c.confirm, a->k) != 0)) {
    if (why && whyLen) snprintf(why, whyLen, "confirm");
    return DANGER_CONFIRM;
  }
  for (int i = 0; i < c.nparams; ++i) {
    const ParamDef* p = nullptr;
    for (int k = 0; k < t->nparams; ++k)
      if (strcmp(t->params[k].k, c.params[i].k) == 0) { p = &t->params[k]; break; }
    if (!p) {
      if (what) *what = c.params[i].k;
      if (why && whyLen) snprintf(why, whyLen, "param:%s", c.params[i].k);
      return BAD_PARAM;
    }
    const char* bad = nullptr;
    if (!paramOk(*p, c.params[i], &bad)) {
      if (what) *what = bad;
      if (why && whyLen) snprintf(why, whyLen, "param:%s", bad ? bad : p->k);
      return BAD_PARAM;
    }
  }
  for (int k = 0; k < t->nparams; ++k) {
    if (!t->params[k].req) continue;
    bool found = false;
    for (int i = 0; i < c.nparams; ++i)
      if (strcmp(t->params[k].k, c.params[i].k) == 0) { found = true; break; }
    if (!found) {
      if (what) *what = t->params[k].k;
      if (why && whyLen) snprintf(why, whyLen, "param:%s", t->params[k].k);
      return BAD_PARAM;
    }
  }
  return OK;
}

size_t ackJson(Json& j, const CmdIn& c, uint16_t code, uint8_t accepted,
               const char* busyGroup, uint32_t ms, const char* why) {
  j.raw("{\"t\":\"ack\",\"v\":1,\"seq\":"); j.unum(nextSeq());
  j.raw(",\"cseq\":"); j.unum(c.cseq);
  j.raw(",\"ok\":"); j.unum(code == OK ? 1 : 0);
  j.raw(",\"code\":"); j.unum(code);
  j.raw(",\"tool\":"); j.str(c.tool);
  j.raw(",\"action\":"); j.str(c.action);
  j.raw(",\"accepted\":"); j.unum(accepted ? 1 : 0);
  j.raw(",\"busy_group\":"); j.str(busyGroup ? busyGroup : "");
  j.raw(",\"ms\":"); j.unum(ms);
  if (why && why[0]) { j.raw(",\"why\":"); j.str(why); }
  j.ch('}');
  j.size();
  return j.len;
}

}  // namespace divcore
