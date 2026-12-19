// Host-side assertions for div_core (no Arduino, no radio).
// Usage: div_core_test <out-dir>  — writes JSON blobs the Python checker reads.
#include <stdio.h>
#include <string.h>

#include <string>

#include "div_core.h"
#include "div_tx_queue.h"

using namespace divcore;

static int failures = 0;

#define CHECK(cond, msg)                                       \
  do {                                                         \
    if (!(cond)) {                                             \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg);      \
      ++failures;                                              \
    }                                                          \
  } while (0)

static std::string slurp(const char* buf, size_t n) { return std::string(buf, n); }

static void writeFile(const std::string& dir, const char* name, const std::string& body) {
  const std::string path = dir + "/" + name;
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) {
    printf("FAIL cannot write %s\n", path.c_str());
    ++failures;
    return;
  }
  fwrite(body.data(), 1, body.size(), f);
  fclose(f);
}

static void initState() {
  State& s = state();
  s.uptime_ms = 12345;
  s.net.mode = "off";
  s.net.ap_on = 0;
  s.net.has_creds = 0;
  s.net.ap_ssid[0] = '\0';
  s.net.ap_ip[0] = '\0';
  s.net.sta_connected = 0;
  s.net.rssi = 0;
  s.ble.on = 1;
  s.ble.conn = 0;
  s.ble.pin_set = 1;
  snprintf(s.ble.name, sizeof s.ble.name, "DIV-R1");
  s.sys.heap_free_b = 290144;
  s.sys.heap_min_b = 284264;
  s.sys.heap_max_block_b = 253940;
  s.sys.psram_b = 0;
  s.sys.sd_mounted = 1;
  s.sys.sd_mount_hz = 1000000;
  s.sys.boot_ms = 912;
  s.rf.mask = 0;
  s.rf.busy = 0;
  s.tool.state = "idle";
  s.last.kind = "";
}

static void testTxQueue() {
  divble::TxQueue q;
  auto noMemory = [](size_t) -> void* { return nullptr; };
  char chunk[244];
  auto drain = [&](size_t limit) {
    std::string bytes;
    while (q.size()) {
      const size_t count = q.pop(chunk, limit);
      bytes.append(chunk, count);
    }
    CHECK(q.capacity() == 2048, "drain releases the extension");
    return bytes;
  };

  // Move the head, wrap in the small ring, then expand into a full 8 KiB.
  std::string a(2047, 'a'), b(199, 'b'), c(6143, 'c');
  CHECK(q.pushLine(a.data(), a.size(), noMemory), "inline data needs no heap");
  CHECK(q.pop(chunk, 200) == 200, "advance head");
  CHECK(q.pushLine(b.data(), b.size(), noMemory), "inline wrap");
  CHECK(!q.pushLine(c.data(), c.size(), noMemory), "allocation failure");
  CHECK(q.size() == 2048 && q.capacity() == 2048, "failed append is atomic");
  CHECK(q.pushLine(c.data(), c.size()) && q.size() == 8192, "grow after wrap");
  CHECK(!q.pushLine("x", 1), "full ring rejects new line");
  CHECK(q.pop(chunk, 200) == 200, "advance expanded head");
  CHECK(q.pushLine(b.data(), b.size()), "expanded wrap");
  CHECK(drain(244) == a.substr(400) + "\n" + b + "\n" + c + "\n" + b + "\n",
        "both wrap boundaries preserve byte order");

  CHECK(q.pushLine("ack", 3), "prior reply");
  const size_t before = q.size();
  CHECK(q.pushLine("header", 6), "page header");
  CHECK(!q.pushLine(a.data(), a.size(), noMemory), "page cannot grow");
  q.rollback(before);
  CHECK(drain(20) == "ack\n", "failed page leaves no partial header");
  CHECK(q.pushLine(c.data(), c.size()), "pending large reply at disconnect");
  q.clear();
  CHECK(q.size() == 0 && q.capacity() == 2048, "disconnect releases extension");
  CHECK(q.pushLine("hello", 5) && drain(20) == "hello\n", "new session has no stale data");

  // Every 12-item page with maximum-width seq/cseq at MTU 23 and 247.
  for (size_t limit : {20u, 244u}) {
    for (int start = 0; start < toolCount(); start += 12) {
      std::string expected(100, 'h');  // budget for the tools header
      CHECK(q.pushLine(expected.data(), expected.size()), "queue page header");
      expected += '\n';
      for (int i = start; i < start + 12 && i < toolCount(); ++i) {
        char buf[2048];
        Json j(buf, sizeof buf);
        j.raw("{\"t\":\"tool\",\"v\":1,\"seq\":4294967295,\"cseq\":4294967295,\"item\":");
        toolJsonAt(j, i, 0, 1);
        j.ch('}');
        CHECK(j.ok && q.pushLine(buf, j.len), "descriptor fits tools page");
        expected.append(buf, j.len);
        expected += '\n';
      }
      CHECK(drain(limit) == expected, "complete tools page across MTU chunks");
    }
  }
}

int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : "/tmp/div_core_out";
  initState();
  testTxQueue();

  // Registry basics ------------------------------------------------
  CHECK(toolCount() == 49, "49 tools");
  CHECK(findTool("subghz.replay") != nullptr, "find subghz.replay");
  CHECK(findTool("nope.nope") == nullptr, "unknown tool is null");
  const ToolDef* scan = findTool("wifi.scan");
  CHECK(scan && !scan->legacy, "wifi.scan is service-backed");
  CHECK(scan && scan->nactions == 2, "wifi.scan actions");
  const ActionDef* stop = scan ? findAction(*scan, "stop") : nullptr;
  CHECK(stop && stop->stop == 1, "wifi.scan stop is idempotent");
  const ToolDef* replay = findTool("subghz.replay");
  const ActionDef* rp = replay ? findAction(*replay, "replay") : nullptr;
  CHECK(rp && rp->danger == 1 && rp->arm == 1 && rp->confirm == 1, "replay is armed+confirmed");

  // Registry walk: every row must be reachable through findAction/validateCmd
  // without reading past its table. Regression 2026-12-06: the generator emitted
  // one array per action (A26_0/A26_1/A26_2) while the tool row said "A26_0, 3",
  // so findAction() ran off A26_0 and the unarmed replay POST panicked the device.
  for (int i = 0; i < toolCount(); ++i) {
    const ToolDef* t = toolAt(i);
    CHECK(t != nullptr, "toolAt non-null");
    if (!t) continue;
    for (int a = 0; a < t->nactions; ++a) {
      CHECK(findAction(*t, t->actions[a].k) == &t->actions[a],
            "findAction resolves the tool's own action row");
      CmdIn c{};
      c.cseq = static_cast<uint32_t>(a + 1);
      snprintf(c.tool, sizeof c.tool, "%s", t->id);
      snprintf(c.action, sizeof c.action, "%s", t->actions[a].k);
      const char* what = nullptr;
      char why[64];
      const uint16_t v = validateCmd(c, 0xFFFFFFFFu, &what, why, sizeof why);
      CHECK(v != UNKNOWN_TOOL && v != UNKNOWN_ACTION, "validateCmd reaches the row");
    }
    for (int p = 0; p < t->nparams; ++p) CHECK(t->params[p].k[0] != 0, "param key");
    for (int st = 0; st < t->nstatus; ++st) CHECK(t->status[st].k[0] != 0, "status key");
  }

  // caps/gate ------------------------------------------------------
  const uint32_t all = 0x1FFFFu;
  CHECK(gateOf(*scan, all) == GATE_OK, "scan gate ok");
  const ToolDef* rfid = findTool("rfid.reader");
  CHECK(rfid && gateOf(*rfid, all & ~CAP_RFID) == GATE_CAP_MISSING, "rfid cap_missing");
  CHECK(strcmp(gateName(GATE_CAP_MISSING), "cap_missing") == 0, "gate name");

  // hello ----------------------------------------------------------
  HelloInfo hi{};
  hi.fw = "0.8.0-div.2";
  hi.build = "deadbee";
  hi.ui = "a1b2c3d4";
  hi.target = "div";
  hi.board = "esp32-div-v2";
  hi.caps = all;
  hi.caps_measured = "2026-12-05";
  hi.pin_required = 1;
  hi.auth = 0;
  char helloBuf[16384];
  Json hj(helloBuf, sizeof helloBuf);
  helloJson(hj, hi);
  CHECK(hj.ok, "hello fits 16 KB");
  std::string hello = slurp(helloBuf, hj.len);
  writeFile(dir, "hello.json", hello);

  // tools / state / caps -------------------------------------------
  char toolsBuf[32768];
  Json tj(toolsBuf, sizeof toolsBuf);
  toolsJson(tj, all, 1);
  CHECK(tj.ok, "tools fit 32 KB");
  writeFile(dir, "tools.json", slurp(toolsBuf, tj.len));

  char stateBuf[4096];
  Json sj(stateBuf, sizeof stateBuf);
  stateJson(sj, state());
  CHECK(sj.ok, "state fits 4 KB");
  writeFile(dir, "state.json", slurp(stateBuf, sj.len));

  char capsBuf[8192];
  Json cj(capsBuf, sizeof capsBuf);
  capsJson(cj, all, hi, state());
  CHECK(cj.ok, "caps fit 8 KB");
  writeFile(dir, "caps.json", slurp(capsBuf, cj.len));

  // event ring -----------------------------------------------------
  for (int i = 0; i < 40; ++i) {
    Event e{};
    e.cseq = static_cast<uint32_t>(i + 1);
    e.kind = (i % 2) ? "tx" : "rx";
    snprintf(e.tool, sizeof e.tool, "wifi.scan");
    snprintf(e.action, sizeof e.action, "scan");
    e.ok = 1;
    e.code = OK;
    e.ms = static_cast<uint32_t>(i);
    snprintf(e.line, sizeof e.line, "line %d", i);
    snprintf(e.data, sizeof e.data, "{\"aps\":%d}", i);
    eventPush(e);
  }
  CHECK(state().counters.event_drop == 8, "ring drops oldest 8 of 40");
  const uint32_t recentCutoff = lastSeq() - 5;  // before any envelope consumes seq
  char evBuf[8192];
  Json ej(evBuf, sizeof evBuf);
  uint8_t tooOld = 0;
  eventsJson(ej, 5, &tooOld);
  CHECK(ej.ok, "events fit 8 KB");
  CHECK(tooOld == 1, "since=5 is too old");
  writeFile(dir, "events.json", slurp(evBuf, ej.len));
  Json ej2(evBuf, sizeof evBuf);
  uint8_t tooOld2 = 0;
  eventsJson(ej2, recentCutoff, &tooOld2);
  CHECK(tooOld2 == 0, "since=last-5 is inside ring");
  writeFile(dir, "events-recent.json", slurp(evBuf, ej2.len));

  // cmd parse/validate ---------------------------------------------
  CmdIn& scratch = commandScratch();
  scratch.arm = scratch.has_confirm = scratch.nparams = 1;
  strcpy(scratch.confirm, "old");
  strcpy(scratch.params[0].s, "old");
  CHECK(parseCmd("{\"cseq\":42,\"tool\":\"sys.settings\",\"action\":\"get\"}",
                 &commandScratch(), nullptr, 0) == OK, "parse into shared scratch");
  CHECK(scratch.cseq == 42 && !scratch.arm && !scratch.has_confirm &&
        !scratch.confirm[0] && !scratch.nparams && !scratch.params[0].s[0],
        "prior TFT flags and parameters do not reach next command");

  const char* good =
      "{\"t\":\"cmd\",\"v\":1,\"cseq\":7,\"tool\":\"subghz.replay\","
      "\"action\":\"replay\",\"params\":{\"freq\":433.92,\"repeat\":3},"
      "\"arm\":1,\"confirm\":\"replay\"}";
  CmdIn c{};
  char why[64];
  CHECK(parseCmd(good, &c, why, sizeof why) == OK, "parse good cmd");
  CHECK(c.cseq == 7 && strcmp(c.tool, "subghz.replay") == 0 && c.arm == 1 &&
            strcmp(c.confirm, "replay") == 0 && c.nparams == 2,
        "cmd fields");
  const char* what = nullptr;
  CHECK(validateCmd(c, all, &what, why, sizeof why) == OK, "validate good cmd");

  const char* noArm =
      "{\"t\":\"cmd\",\"v\":1,\"cseq\":8,\"tool\":\"subghz.replay\","
      "\"action\":\"replay\",\"params\":{},\"confirm\":\"replay\"}";
  CmdIn c2{};
  CHECK(parseCmd(noArm, &c2, why, sizeof why) == OK, "parse no-arm cmd");
  CHECK(validateCmd(c2, all, &what, why, sizeof why) == NOT_ARMED, "replay needs arm");

  const char* badParam =
      "{\"t\":\"cmd\",\"v\":1,\"cseq\":9,\"tool\":\"subghz.replay\","
      "\"action\":\"capture\",\"params\":{\"nope\":1}}";
  CmdIn c3{};
  CHECK(parseCmd(badParam, &c3, why, sizeof why) == OK, "parse bad-param cmd");
  CHECK(validateCmd(c3, all, &what, why, sizeof why) == BAD_PARAM, "unknown param rejected");

  const char* badRange =
      "{\"t\":\"cmd\",\"v\":1,\"cseq\":10,\"tool\":\"subghz.replay\","
      "\"action\":\"capture\",\"params\":{\"repeat\":99}}";
  CmdIn c4{};
  CHECK(parseCmd(badRange, &c4, why, sizeof why) == OK, "parse range cmd");
  CHECK(validateCmd(c4, all, &what, why, sizeof why) == BAD_PARAM, "range rejected");

  CmdIn c5{};
  CHECK(parseCmd("{\"t\":\"cmd\",", &c5, why, sizeof why) == BAD_JSON, "truncated json");
  CmdIn c6{};
  CHECK(parseCmd("{\"t\":\"cmd\",\"v\":2,\"cseq\":1,\"tool\":\"wifi.scan\",\"action\":\"scan\"}",
                 &c6, why, sizeof why) == BAD_VERSION, "v=2 rejected");
  CmdIn c7{};
  CHECK(parseCmd("{\"t\":\"cmd\",\"v\":1,\"cseq\":1,\"tool\":\"x.y\",\"action\":\"scan\"}",
                 &c7, why, sizeof why) == OK, "parse unknown tool");
  CHECK(validateCmd(c7, all, &what, why, sizeof why) == UNKNOWN_TOOL, "unknown tool");

  const char* noConfirm =
      "{\"t\":\"cmd\",\"v\":1,\"cseq\":11,\"tool\":\"ir.universal\","
      "\"action\":\"send\",\"params\":{\"profile\":\"tv\"},\"arm\":1}";
  CmdIn c8{};
  CHECK(parseCmd(noConfirm, &c8, why, sizeof why) == OK, "parse no-confirm cmd");
  CHECK(validateCmd(c8, all, &what, why, sizeof why) == DANGER_CONFIRM, "send needs confirm");

  char ackBuf[512];
  Json aj(ackBuf, sizeof ackBuf);
  ackJson(aj, c, OK, 1, "", 3, "");
  CHECK(aj.ok && strstr(ackBuf, "\"accepted\":1") != nullptr, "ack accepted");
  writeFile(dir, "ack.json", slurp(ackBuf, aj.len));

  printf("%s: %d failure(s)\n", failures ? "FAIL" : "OK", failures);
  return failures ? 1 : 0;
}
