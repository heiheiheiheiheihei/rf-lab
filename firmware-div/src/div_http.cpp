// DIV console transport: a minimal HTTP/1.1 + SSE server on port 80 built only
// from the Arduino-ESP32 core (WiFiServer/WiFiClient). It deliberately does not
// use the global WebServer so the legacy upstream features keep their own
// server and port 80 is owned solely while the console runs.
//
// Contract: docs/06-div-ui-contract.md §3; design: docs/mvp1-design.md §1-§2.
//
// Endpoints
//   GET  /                 embedded DIV page (gzip when div_web_asset.h exists)
//   GET  /favicon.ico      204
//   GET  /api/hello        full hello (16 KB transient buffer, 49 tool summaries)
//   GET  /api/state        state snapshot (2 KB transient buffer)
//   GET  /api/tools        chunked stream of the 49 full descriptors, one by one
//   GET  /api/events?since=N  ring replay (8 KB transient, Last-Event-ID honored)
//   GET  /api/sse          SSE: hello + state (<=1 Hz / on wake) + events + ping
//   POST /api/cmd          parse -> validate -> dispatch, ack in the body
//   OPTIONS *              CORS preflight
//
// The request path is a per-tick state machine: bytes are only read while the
// socket reports them, so a slow client cannot stall loop(). Response writes use
// lwIP MSG_DONTWAIT with a small bounded retry budget; if a peer stops reading,
// its connection is dropped instead of blocking the UI loop.
#include "div_http.h"

#include "div_net.h"

#include <fcntl.h>

#include <Arduino.h>
#include <WiFi.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lwip/sockets.h>

#include "div_core.h"
#include "div_rt.h"
#include "div_services.h"

// The Web agent's generated page, when present. Absent until then, so the root
// endpoint serves a small built-in placeholder instead of a 404.
#if defined(__has_include)
#if __has_include("div_web_asset.h")
#include "div_web_asset.h"
#define DIVHTTP_HAS_WEB_ASSET 1
#ifndef DIV_WEB_GZ_LEN
#define DIV_WEB_GZ_LEN (sizeof(DIV_WEB_GZ))
#endif
#endif
#endif

namespace divhttp {
namespace {

constexpr int kMaxReq = 4;      // concurrent ordinary HTTP clients
constexpr int kMaxSse = 2;      // contract §3.11
constexpr size_t kHdrMax = 1536;   // request line + headers
constexpr size_t kBodyMax = 2048;  // POST /api/cmd body
constexpr size_t kReqBuf = kHdrMax + kBodyMax + 1;  // + NUL for parseCmd()

constexpr uint32_t kIdleTimeoutMs = 5000;   // nothing received at all
constexpr uint32_t kReadTimeoutMs = 3000;   // stalled mid-request
constexpr uint32_t kTickBudgetUs = 12000;   // request handling per tick
constexpr uint32_t kWriteBudgetMs = 50;     // bounded socket write
constexpr uint32_t kChunkBudgetMs = 300;  // TCP window on Mark/STA is slow (RTT ~80 ms)
constexpr uint32_t kTickEventMs = 50;   // <=20 event frames/s
constexpr int kMaxEventFrames = 20;     // hard cap per flush (contract §3.4)
constexpr uint32_t kStateMinMs = 200;   // <=5 state frames/s
constexpr uint32_t kStateIdleMs = 1000; // idle heartbeat
constexpr uint32_t kPingMs = 10000;

// ── socket writes ───────────────────────────────────────────────────────────
// WiFiClient::write() retries for up to 10 s when the peer stops reading. That
// is fine for one request but not for a loop() that also drives the TFT, so the
// transport writes with lwIP directly and gives each response a hard budget.
bool sockWrite(WiFiClient& c, const void* data, size_t len, uint32_t budgetMs) {
  if (len == 0) return true;
  const uint8_t* p = static_cast<const uint8_t*>(data);
  size_t off = 0;
  const uint32_t start = millis();
  while (off < len) {
    size_t slice = len - off;
    if (slice > 4096) slice = 4096;
    // WiFiClient::write() is the Arduino-locked path; raw lwip_send() from the
    // loop wedged the STA link after ~3.5 KB (measured 2026-12-06). The client
    // timeout bounds a stalled peer.
    const size_t n = c.write(p + off, slice);
    if (n > 0) {
      off += n;
      continue;
    }
    if (millis() - start >= budgetMs) return false;
    delay(1);
  }
  return true;
}

bool chunkWrite(WiFiClient& c, const void* data, size_t len, uint32_t budgetMs) {
  char head[16];
  const int n = snprintf(head, sizeof head, "%lx\r\n", static_cast<unsigned long>(len));
  if (n <= 0) return false;
  return sockWrite(c, head, static_cast<size_t>(n), budgetMs) &&
         sockWrite(c, data, len, budgetMs) &&
         sockWrite(c, "\r\n", 2, budgetMs);
}

const char* statusText(int status) {
  switch (status) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    default: return "Error";
  }
}

bool sendHead(WiFiClient& c, int status, const char* ctype, size_t contentLen,
              const char* extra, bool keepAlive) {
  char hdr[384];
  const bool ownCache = extra && strstr(extra, "Cache-Control:") != nullptr;
  const int n = snprintf(hdr, sizeof hdr,
                         "HTTP/1.1 %d %s\r\n"
                         "Access-Control-Allow-Origin: *\r\n"
                         "%s"
                         "Content-Type: %s\r\n"
                         "%s"
                         "Content-Length: %u\r\n"
                         "Connection: %s\r\n"
                         "\r\n",
                         status, statusText(status),
                         ownCache ? "" : "Cache-Control: no-store\r\n",
                         ctype ? ctype : "text/plain",
                         extra ? extra : "", static_cast<unsigned>(contentLen),
                         keepAlive ? "keep-alive" : "close");
  if (n <= 0 || n >= static_cast<int>(sizeof hdr)) return false;
  return sockWrite(c, hdr, static_cast<size_t>(n), 20);
}

bool sendChunkedHead(WiFiClient& c, const char* ctype, bool keepAlive) {
  char hdr[320];
  const int n = snprintf(hdr, sizeof hdr,
                         "HTTP/1.1 200 OK\r\n"
                         "Access-Control-Allow-Origin: *\r\n"
                         "Cache-Control: no-store\r\n"
                         "Content-Type: %s\r\n"
                         "X-Accel-Buffering: no\r\n"
                         "Transfer-Encoding: chunked\r\n"
                         "Connection: %s\r\n"
                         "\r\n",
                         ctype ? ctype : "application/json; charset=utf-8",
                         keepAlive ? "keep-alive" : "close");
  if (n <= 0 || n >= static_cast<int>(sizeof hdr)) return false;
  return sockWrite(c, hdr, static_cast<size_t>(n), 20);
}

// ── small JSON / header helpers ─────────────────────────────────────────────
char lowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool headerValue(const char* b, size_t n, const char* name, char* out, size_t outN) {
  size_t i = 0;
  while (i + 1 < n && !(b[i] == '\r' && b[i + 1] == '\n')) ++i;
  if (i + 1 >= n) return false;
  i += 2;
  const size_t nl = strlen(name);
  while (i + 1 < n) {
    size_t e = i;
    while (e + 1 < n && !(b[e] == '\r' && b[e + 1] == '\n')) ++e;
    size_t c = i;
    while (c < e && b[c] != ':') ++c;
    if (c < e && c - i == nl) {
      bool match = true;
      for (size_t k = 0; k < nl && match; ++k)
        match = lowerAscii(b[i + k]) == lowerAscii(name[k]);
      if (match) {
        size_t v = c + 1;
        while (v < e && (b[v] == ' ' || b[v] == '\t')) ++v;
        size_t vn = e - v;
        while (vn && (b[v + vn - 1] == ' ' || b[v + vn - 1] == '\t')) --vn;
        if (vn >= outN) vn = outN - 1;
        memcpy(out, b + v, vn);
        out[vn] = '\0';
        return true;
      }
    }
    i = e + 2;
  }
  return false;
}

bool queryU32(const char* query, const char* key, uint32_t* out) {
  const size_t kl = strlen(key);
  const char* p = query;
  while (p && *p) {
    if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
      char* end = nullptr;
      const unsigned long v = strtoul(p + kl + 1, &end, 10);
      if (end != p + kl + 1) {
        *out = static_cast<uint32_t>(v);
        return true;
      }
      return false;
    }
    p = strchr(p, '&');
    if (p) ++p;
  }
  return false;
}

// Last "key":<digits> in a JSON scan (top-level fields are written first, so
// this avoids matching a same-named key inside a nested data object).
uint32_t jsonU32FieldLast(const char* p, const char* end, const char* key) {
  const size_t kl = strlen(key);
  uint32_t last = 0;
  for (const char* q = p; q + kl + 2 < end; ++q) {
    if (q[0] != '"' || strncmp(q + 1, key, kl) != 0 || q[kl + 1] != '"' ||
        q[kl + 2] != ':')
      continue;
    const char* v = q + kl + 3;
    while (v < end && (*v == ' ' || *v == '\t')) ++v;
    uint32_t out = 0;
    bool any = false;
    while (v < end && *v >= '0' && *v <= '9') {
      out = out * 10u + static_cast<uint32_t>(*v - '0');
      any = true;
      ++v;
    }
    if (any) last = out;
  }
  return last;
}

// First "key":<digits> in a JSON object scan (event seq is written first).
uint32_t jsonU32Field(const char* p, const char* end, const char* key) {
  const size_t kl = strlen(key);
  for (const char* q = p; q + kl + 2 < end; ++q) {
    if (q[0] == '"' && strncmp(q + 1, key, kl) == 0 && q[kl + 1] == '"' &&
        q[kl + 2] == ':') {
      const char* v = q + kl + 3;
      while (v < end && (*v == ' ' || *v == '\t')) ++v;
      uint32_t out = 0;
      bool any = false;
      while (v < end && *v >= '0' && *v <= '9') {
        out = out * 10u + static_cast<uint32_t>(*v - '0');
        any = true;
        ++v;
      }
      if (any) return out;
      return 0;
    }
  }
  return 0;
}

// ── per-client state ────────────────────────────────────────────────────────
struct ReqSlot {
  WiFiClient c;
  uint8_t state;  // 0 free, 1 reading, 2 streaming the gzip page
  uint32_t startMs;
  uint32_t lastRxMs;
  size_t len;
  uint32_t pageOff;
  uint32_t queuedMs;
  char buf[kReqBuf];
};

struct PendingCmd { uint8_t slot; divcore::CmdIn cmd; };
struct CmdAck {
  uint8_t slot;
  uint16_t code;
  uint8_t accepted;
  uint16_t ms;
  char busy[16];
  char why[48];
  uint16_t len;
  char body[768];
};
QueueHandle_t s_qCmd = nullptr;
QueueHandle_t s_qAck = nullptr;

struct SseSlot {
  WiFiClient c;
  uint8_t used;
  uint32_t connectMs;
  uint32_t lastStateMs;
  uint32_t lastEventMs;
  uint32_t lastPingMs;
  uint32_t cursor;
};

struct Parsed {
  char method[8];
  char path[96];
  char query[96];
  size_t hdrEnd;
  size_t contentLen;
};

WiFiServer s_server(80, kMaxReq + kMaxSse);
ReqSlot s_req[kMaxReq];
SseSlot s_sse[kMaxSse];
uint8_t s_sseCount = 0;
bool s_listening = false;
volatile bool s_wake = false;

void closeReq(ReqSlot& s) {
  s.c.stop();
  s.c = WiFiClient();
  s.state = 0;
  s.len = 0;
  s.pageOff = 0;
}

void sendRawJson(ReqSlot& s, int status, const char* body, size_t len,
                 const char* extra) {
  const bool ok = sendHead(s.c, status, "application/json; charset=utf-8", len, extra,
                           false) &&
                  sockWrite(s.c, body, len, kWriteBudgetMs);
  if (!ok) Serial.printf("[http] response write failed (%d)\n", status);
  closeReq(s);
}

void sendError(ReqSlot& s, int status, const char* msg) {
  char body[96];
  const int n = snprintf(body, sizeof body, "{\"error\":\"%s\"}", msg);
  sendRawJson(s, status, body, n > 0 ? static_cast<size_t>(n) : 0, nullptr);
}

void sendOptions(ReqSlot& s) {
  static const char kHdr[] =
      "HTTP/1.1 204 No Content\r\n"
      "Access-Control-Allow-Origin: *\r\n"
      "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
      "Access-Control-Allow-Headers: Content-Type, Last-Event-ID\r\n"
      "Access-Control-Max-Age: 3600\r\n"
      "Cache-Control: no-store\r\n"
      "Content-Length: 0\r\n"
      "Connection: close\r\n"
      "\r\n";
  sockWrite(s.c, kHdr, sizeof(kHdr) - 1, 20);
  closeReq(s);
}

// ── SSE ─────────────────────────────────────────────────────────────────────
bool sseFrame(SseSlot& s, const char* json, size_t len) {
  return chunkWrite(s.c, "data: ", 6, kChunkBudgetMs) &&
         chunkWrite(s.c, json, len, 20) &&
         chunkWrite(s.c, "\n\n", 2, kChunkBudgetMs);
}

void closeSse(SseSlot& s, bool dropped) {
  if (!s.used) return;
  s.c.stop();
  s.c = WiFiClient();
  s.used = 0;
  if (s_sseCount) --s_sseCount;
  divrt::setTransportClient(-1);
  if (dropped) divrt::noteConnDrop();
}

void evictOldestSse() {
  int victim = -1;
  for (int i = 0; i < kMaxSse; ++i) {
    if (!s_sse[i].used) continue;
    if (victim < 0 || s_sse[i].connectMs < s_sse[victim].connectMs) victim = i;
  }
  if (victim >= 0) {
    Serial.printf("[http] sse evict oldest (max %d)\n", kMaxSse);
    closeSse(s_sse[victim], true);
  }
}

size_t compactHello(char* out, size_t cap) {
  const divcore::HelloInfo h = divrt::hello();
  divcore::Json j(out, cap);
  j.raw("{\"t\":\"hello\",\"v\":1,\"seq\":");
  j.unum(divcore::nextSeq());
  j.raw(",\"fw\":");
  j.str(h.fw);
  j.raw(",\"build\":");
  j.str(h.build);
  j.raw(",\"ui\":");
  j.str(h.ui);
  j.raw(",\"proto\":1,\"target\":");
  j.str(h.target);
  j.raw(",\"board\":");
  j.str(h.board);
  j.raw(",\"tools_meta\":{\"n\":");
  j.unum(static_cast<unsigned long long>(divcore::toolCount()));
  j.raw(",\"ver\":1,\"hash\":\"v1\"}");
  j.raw(",\"pin_required\":");
  j.unum(h.pin_required);
  j.raw(",\"auth\":0}");
  j.size();
  return j.ok ? j.len : 0;
}

// Highest event seq currently in the ring (0 when empty).
uint32_t latestEventSeq() {
  char* buf = static_cast<char*>(malloc(16384));
  if (!buf) return 0;
  divcore::Json j(buf, 16384);
  uint8_t tooOld = 0;
  divcore::eventsJson(j, 0, &tooOld);
  uint32_t cursor = 0;
  if (j.ok) cursor = jsonU32FieldLast(buf, buf + j.len, "cursor");
  free(buf);
  return cursor;
}

bool sseFlushEvents(SseSlot& s, uint32_t now) {
  if (now - s.lastEventMs < kTickEventMs) return true;
  s.lastEventMs = now;
  // 8 KB, not 16 KB: the ring holds <=32 events and under the idle heap
  // (~36-40 KB) a 16 KB block often fails, which silently dropped done/err
  // events from every SSE client (measured 2026-12-06).
  char* buf = static_cast<char*>(malloc(8192));
  if (!buf) return true;  // transient OOM: retry on the next tick
  divcore::Json j(buf, 8192);
  uint8_t tooOld = 0;
  divcore::eventsJson(j, s.cursor, &tooOld);
  if (tooOld) s.lastStateMs = 0;  // client missed events: force a state snapshot

  bool ok = true;
  int frames = 0;
  const char* items = strstr(buf, "\"items\":[");
  if (items) {
    const char* p = items + 9;  // strlen("\"items\":[")
    while (ok && frames < kMaxEventFrames) {
      while (*p == ' ') ++p;
      if (*p != '{') break;
      // Find the end of this object, tracking strings and nested objects.
      const char* q = p;
      int depth = 0;
      bool inStr = false;
      bool esc = false;
      for (; *q; ++q) {
        const char c = *q;
        if (inStr) {
          if (esc) {
            esc = false;
          } else if (c == '\\') {
            esc = true;
          } else if (c == '"') {
            inStr = false;
          }
        } else if (c == '"') {
          inStr = true;
        } else if (c == '{') {
          ++depth;
        } else if (c == '}') {
          --depth;
          if (depth == 0) {
            ++q;
            break;
          }
        }
      }
      if (depth != 0) break;  // buffer cut mid-object: send it on the next tick
      if (!sseFrame(s, p, static_cast<size_t>(q - p))) {
        ok = false;
        break;
      }
      const uint32_t seq = jsonU32Field(p, q, "seq");
      if (seq) s.cursor = seq;
      ++frames;
      p = q;
      if (*p == ',') {
        ++p;
      } else {
        break;
      }
    }
  }
  free(buf);
  return ok;
}

bool ssePushState(SseSlot& s, const char* json, size_t len) {
  return sseFrame(s, json, len);
}

bool stateDue(const SseSlot& s, uint32_t now) {
  if (now - s.lastStateMs >= kStateIdleMs) return true;
  // wake() flushes "immediately" but never above the 5 Hz contract ceiling.
  return s_wake && now - s.lastStateMs >= kStateMinMs;
}

void sseTick(uint32_t now) {
  for (int i = 0; i < kMaxSse; ++i) {
    SseSlot& s = s_sse[i];
    if (!s.used) continue;
    if (!s.c.connected()) {
      closeSse(s, true);
      continue;
    }
    if (!sseFlushEvents(s, now)) {
      closeSse(s, true);
      continue;
    }
  }

  bool needState = false;
  for (int i = 0; i < kMaxSse; ++i)
    if (s_sse[i].used && stateDue(s_sse[i], now)) needState = true;

  bool stateSent = false;
  if (needState && s_sseCount) {
    char* buf = static_cast<char*>(malloc(2048));
    if (buf) {
      divcore::Json j(buf, 2048);
      const size_t n = divcore::stateJson(j, divcore::state());
      if (j.ok) {
        for (int i = 0; i < kMaxSse; ++i) {
          SseSlot& s = s_sse[i];
          if (!s.used || !stateDue(s, now)) continue;
          if (ssePushState(s, buf, n)) {
            s.lastStateMs = now;
            stateSent = true;
          } else {
            closeSse(s, true);
          }
        }
      } else {
        Serial.printf("[http] state json overflow\n");
      }
      free(buf);
    }
  }

  for (int i = 0; i < kMaxSse; ++i) {
    SseSlot& s = s_sse[i];
    if (!s.used) continue;
    if (now - s.lastPingMs < kPingMs) continue;
    if (chunkWrite(s.c, ": ping\n\n", 8, kChunkBudgetMs)) {
      s.lastPingMs = now;
    } else {
      closeSse(s, true);
    }
  }

  // wake() may arrive inside the 5 Hz window: keep it pending until a state
  // frame is actually sent (or drop it when no stream is connected).
  if (!s_sseCount || stateSent) s_wake = false;
}

bool sinceOf(const Parsed& r, const char* hdrs, uint32_t* out) {
  if (queryU32(r.query, "since", out)) return true;
  char val[24];
  if (headerValue(hdrs, r.hdrEnd, "last-event-id", val, sizeof val)) {
    char* end = nullptr;
    const unsigned long v = strtoul(val, &end, 10);
    if (end != val && *end == '\0') {
      *out = static_cast<uint32_t>(v);
      return true;
    }
  }
  return false;
}

void serveSse(ReqSlot& s, const Parsed& r);
void serveCmd(ReqSlot& s, const Parsed& r);

// ── GET handlers ────────────────────────────────────────────────────────────
void pageTick(ReqSlot& s) {
  if (s.state != 2) return;
  const uint32_t total = static_cast<uint32_t>(DIV_WEB_GZ_LEN);
  if (s.pageOff >= total) {
    closeReq(s);
    return;
  }
  const size_t remain = static_cast<size_t>(total - s.pageOff);
  const size_t n = remain > 2048 ? 2048 : remain;
  // A page chunk can stall on the TCP window (phone still parsing the previous
  // chunk); give it a real budget instead of aborting the transfer.
  if (!sockWrite(s.c, DIV_WEB_GZ + s.pageOff, n, 60)) {
    closeReq(s);
    return;
  }
  s.pageOff += static_cast<uint32_t>(n);
  if (s.pageOff >= total) closeReq(s);
}

void servePage(ReqSlot& s) {
#ifdef DIVHTTP_HAS_WEB_ASSET
  // 50 KB gzip does not fit in one 50 ms write: stream 2 KB per tick so the
  // TFT/SSE stay responsive and the browser gets the whole page.
  const size_t len = static_cast<size_t>(DIV_WEB_GZ_LEN);
  if (!sendHead(s.c, 200, "text/html; charset=utf-8", len,
                "Content-Encoding: gzip\r\nCache-Control: max-age=300\r\n", false)) {
    Serial.printf("[http] page head failed\n");
    closeReq(s);
    return;
  }
  s.state = 2;
  s.pageOff = 0;
#else
  static const char kPage[] =
      "<!doctype html><html><head><meta charset=\"utf-8\">"
      "<title>DIV console</title>"
      "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
      "<style>body{font-family:system-ui,sans-serif;background:#0b0f14;color:#e6edf3;"
      "display:grid;place-items:center;min-height:100vh;margin:0}"
      "main{text-align:center;padding:2rem}code{color:#7ee787}"
      "a{color:#79c0ff}</style></head><body><main>"
      "<h1>DIV console</h1><p>DIV console: API ready, page pending.</p>"
      "<p><code>GET /api/hello</code> - <code>GET /api/state</code> - "
      "<code>GET /api/tools</code> - <code>GET /api/events</code> - "
      "<code>GET /api/sse</code> - <code>POST /api/cmd</code></p>"
      "</main></body></html>";
  const size_t n = sizeof(kPage) - 1;
  const bool ok = sendHead(s.c, 200, "text/html; charset=utf-8", n, nullptr, false) &&
                  sockWrite(s.c, kPage, n, kChunkBudgetMs);
  if (!ok) Serial.printf("[http] placeholder write failed\n");
  closeReq(s);
#endif
}

void serveHello(ReqSlot& s, const Parsed& r) {
  // Streamed chunk by chunk: the full hello is ~12.4 KB and the idle heap is
  // ~40 KB, so a single 16 KB malloc fails once the AP + NimBLE are up
  // (measured 2026-12-06: {"error":"oom"} with a 30 KB largest block).
  if (!sendChunkedHead(s.c, "application/json; charset=utf-8", false)) {
    closeReq(s);
    return;
  }
  const divcore::HelloInfo h = divrt::hello();
  char buf[3072];  // hello head is 2.4 KB; one summary <= 291 B
  // Loopback acceptance probes print over 115200-baud serial (~11.5 KB/s), far
  // slower than the normal 50 ms chunk budget, so a self-connection gets a
  // longer per-chunk budget instead of aborting midway. Real clients keep 50 ms.
  const uint32_t budget = (s.c.remoteIP() == WiFi.softAPIP()) ? 2000 : kChunkBudgetMs;
  bool ok;
  {
    divcore::Json j(buf, sizeof buf);
    const size_t n = divcore::helloHeadJson(j, h);
    if (!j.ok || n == 0) {
      Serial.println("[http] hello head overflow");
      closeReq(s);
      return;
    }
    ok = chunkWrite(s.c, buf, n, budget);
  }
  // Additive `?lite=1`: caps/heap-sized header + limits only (no 49 summaries).
  // The serial acceptance tunnel cannot hold the full 12.4 KB in one probe
  // buffer; normal TCP clients keep the full hello.
  uint32_t lite = 0;
  const int count = (queryU32(r.query, "lite", &lite) && lite) ? 0 : divcore::toolCount();
  for (int i = 0; ok && i < count; ++i) {
    divcore::Json j(buf, sizeof buf);
    const divcore::ToolDef* t = divcore::toolAt(i);
    const size_t n = t ? divcore::helloToolJson(j, *t, h, i > 0) : 0;
    if (!j.ok || n == 0) {
      Serial.printf("[http] hello tool %d overflow\n", i);
      ok = false;
      break;
    }
    ok = chunkWrite(s.c, buf, n, budget);
  }
  if (ok) {
    divcore::Json j(buf, sizeof buf);
    const size_t n = divcore::helloTailJson(j, h);
    ok = j.ok && n > 0 && chunkWrite(s.c, buf, n, budget);
  }
  if (ok) ok = sockWrite(s.c, "0\r\n\r\n", 5, kChunkBudgetMs);
  if (!ok) Serial.println("[http] hello stream aborted");
  closeReq(s);
}

void serveState(ReqSlot& s) {
  // Static: one HTTP handler runs at a time (single loop today, one HTTP task
  // after Phase 1), and the 2 KB malloc failed under the task experiment.
  static char buf[2048];
  divcore::Json j(buf, sizeof buf);
  const size_t n = divcore::stateJson(j, divcore::state());
  if (!j.ok) {
    sendError(s, 500, "state_overflow");
    return;
  }
  sendRawJson(s, 200, buf, n, nullptr);
}

// 49 descriptors are streamed one at a time: no ~20 KB transient buffer.
void serveTools(ReqSlot& s, const Parsed& r) {
  if (!sendChunkedHead(s.c, "application/json; charset=utf-8", false)) {
    closeReq(s);
    return;
  }
  const uint32_t seq = divcore::nextSeq();
  char head[96];
  const int hn = snprintf(head, sizeof head,
                         "{\"t\":\"tools\",\"v\":1,\"seq\":%lu,\"items\":[",
                         static_cast<unsigned long>(seq));
  bool ok = hn > 0 && chunkWrite(s.c, head, static_cast<size_t>(hn), kChunkBudgetMs);

  static char item[1536];
  static char batch[4096];
  if (!ok) {
    closeReq(s);
    return;
  }
  // Additive paging for clients with a small heap: /api/tools?page=0&n=16.
  // Default (no page/n) is the full 49-item list, unchanged.
  uint32_t page = 0, per = 0;
  const bool paged = queryU32(r.query, "n", &per) && per > 0 &&
                     queryU32(r.query, "page", &page);
  const int first = paged ? static_cast<int>(page * per) : 0;
  int count = divcore::toolCount();
  if (paged) {
    count = (first < count) ? static_cast<int>(per) : 0;
    if (first + count > divcore::toolCount()) count = divcore::toolCount() - first;
  }
  size_t used = 0;
  auto flush = [&]() -> bool {
    if (!used) return true;
    const bool f = chunkWrite(s.c, batch, used, kChunkBudgetMs);
    used = 0;
    return f;
  };
  for (int k = 0; ok && k < count; ++k) {
    const int i = first + k;
    divcore::Json j(item, 1536);
    const size_t n = divcore::toolJsonAt(j, i, divrt::caps(), 1);
    if (!j.ok) {
      Serial.printf("[http] descriptor %d overflow\n", i);
      ok = false;
      break;
    }
    if (n == 0) {
      ok = false;
      break;
    }
    const size_t need = n + (k ? 1 : 0);
    if (used + need > 4096 && !flush()) {
      ok = false;
      break;
    }
    if (k) batch[used++] = ',';
    memcpy(batch + used, item, n);
    used += n;
  }
  if (ok) ok = flush();
  if (ok) ok = chunkWrite(s.c, "]}", 2, kChunkBudgetMs);
  if (ok) ok = sockWrite(s.c, "0\r\n\r\n", 5, kChunkBudgetMs);
  if (!ok) Serial.printf("[http] tools stream aborted\n");
  closeReq(s);
}

bool queryStr(const char* q, const char* key, char* out, size_t n) {
  if (!q || !out || n == 0) return false;
  const size_t kl = strlen(key);
  const char* p = q;
  while ((p = strstr(p, key)) != nullptr) {
    const bool atStart = (p == q) || (p[-1] == '&' || p[-1] == '?');
    if (atStart && p[kl] == '=') {
      p += kl + 1;
      size_t o = 0;
      while (p[o] && p[o] != '&' && o + 1 < n) {
        out[o] = p[o];
        ++o;
      }
      out[o] = '\0';
      return true;
    }
    ++p;
  }
  return false;
}

// Additive row snapshot for the Web specialized panels: the event ring is only
// 192 B per event, far below a 32-row AP/BLE/file table. TFT uses the same
// getters, so Web and TFT show one source of truth.
void serveRows(ReqSlot& s, const Parsed& r) {
  char tool[48] = "";
  queryStr(r.query, "tool", tool, sizeof tool);
  static char buf[4096];
  divcore::Json j(buf, sizeof buf);
  j.raw("{\"t\":\"rows\",\"v\":1,\"tool\":"); j.str(tool);
  j.raw(",\"rows\":[");
  bool first = true;
  if (strcmp(tool, "wifi.scan") == 0) {
    const int n = divsvc::wifiRows();
    for (int i = 0; i < n; ++i) {
      const divsvc::ApRow* w = divsvc::wifiRow(i);
      if (!w) continue;
      if (!first) j.ch(',');
      first = false;
      j.raw("{\"ssid\":"); j.str(w->ssid);
      j.raw(",\"rssi\":"); j.num(static_cast<long long>(w->rssi));
      j.raw(",\"ch\":"); j.unum(w->ch);
      j.raw(",\"auth\":"); j.str(w->auth);
      j.ch('}');
    }
  } else if (strcmp(tool, "ble.scan") == 0) {
    const int n = divsvc::bleRows();
    for (int i = 0; i < n; ++i) {
      const divsvc::BleRow* b = divsvc::bleRow(i);
      if (!b) continue;
      if (!first) j.ch(',');
      first = false;
      j.raw("{\"name\":"); j.str(b->name);
      j.raw(",\"mac\":"); j.str(b->mac);
      j.raw(",\"rssi\":"); j.num(static_cast<long long>(b->rssi));
      j.ch('}');
    }
  } else if (strcmp(tool, "tools.sd_manager") == 0) {
    const int n = divsvc::sdRows();
    for (int i = 0; i < n; ++i) {
      const divsvc::SdRow* d = divsvc::sdRow(i);
      if (!d) continue;
      if (!first) j.ch(',');
      first = false;
      j.raw("{\"name\":"); j.str(d->name);
      j.raw(",\"size\":"); j.unum(d->size);
      j.ch('}');
    }
  }
  j.raw("]}");
  if (!j.ok) {
    sendError(s, 500, "rows_overflow");
    return;
  }
  sendRawJson(s, 200, buf, j.len, nullptr);
}

void serveEvents(ReqSlot& s, const Parsed& r) {
  uint32_t since = 0;
  if (!sinceOf(r, s.buf, &since)) since = 0;
  // Stream the ring instead of one 8-24 KB buffer: a full 32-event ring is
  // ~16 KB and malloc() for it fails right after a scan (max block < 8 KB).
  if (!sendChunkedHead(s.c, "application/json; charset=utf-8", false)) {
    closeReq(s);
    return;
  }
  char buf[1024];
  bool ok = true;
  {
    divcore::Json j(buf, sizeof buf);
    j.raw("{\"t\":\"events\",\"v\":1,\"seq\":");
    j.unum(divcore::nextSeq());
    j.raw(",\"items\":[");
    ok = chunkWrite(s.c, buf, j.len, kChunkBudgetMs);
  }
  bool first = true;
  const int n = divcore::eventsCount();
  for (int i = 0; ok && i < n; ++i) {
    const divcore::Event* ev = divcore::eventsAt(i);
    if (!ev || (since && ev->seq <= since)) continue;
    divcore::Json j(buf, sizeof buf);
    if (!first) j.ch(',');
    const size_t m = divcore::eventJson(j, *ev);
    if (!j.ok || m == 0) {
      ok = false;
      break;
    }
    ok = chunkWrite(s.c, buf, m, kChunkBudgetMs);
    first = false;
  }
  if (ok) {
    divcore::Json j(buf, sizeof buf);
    j.raw("],\"cursor\":");
    j.unum(divcore::eventsCursor());
    j.ch('}');
    ok = chunkWrite(s.c, buf, j.len, kChunkBudgetMs);
  }
  if (ok) ok = sockWrite(s.c, "0\r\n\r\n", 5, kChunkBudgetMs);
  else Serial.println("[http] events stream aborted");
  closeReq(s);
}

// ── POST /api/cmd ───────────────────────────────────────────────────────────
int httpStatusFor(uint16_t code) {
  switch (code) {
    case divcore::OK: return 202;
    case divcore::BAD_JSON:
    case divcore::BAD_VERSION:
    case divcore::UNKNOWN_ACTION:
    case divcore::BAD_PARAM: return 400;
    case divcore::UNKNOWN_TOOL: return 404;
    case divcore::NOT_ARMED:
    case divcore::DANGER_CONFIRM: return 403;
    case divcore::CAP_MISSING:
    case divcore::BUSY:
    case divcore::OTA_TARGET: return 409;
    case divcore::QUEUE_FULL: return 503;
    case divcore::AUTH_REQUIRED:
    case divcore::PIN_WRONG: return 401;
    case divcore::TIMEOUT: return 504;
    case divcore::HW_FAULT: return 500;
    case divcore::UNSUPPORTED: return 501;
    case divcore::RATE_LIMIT: return 429;
    default: return 400;
  }
}

void serveCmd(ReqSlot& s, const Parsed& r) {
  divcore::CmdIn cmd;
  char why[64] = "";
  char body[768];
  divcore::Json j(body, sizeof body);
  const char* what = "";
  uint16_t code = divcore::parseCmd(s.buf + r.hdrEnd, &cmd, why, sizeof why);
  if (code == divcore::OK)
    code = divcore::validateCmd(cmd, divrt::caps(), &what, why, sizeof why);
  if (code != divcore::OK) {
    const size_t n = divcore::ackJson(j, cmd, code, 0, "", 0, why);
    sendRawJson(s, httpStatusFor(code), body, n, nullptr);
    closeReq(s);
    return;
  }
  if (!divrt::httpTaskActive()) {
    // AP mode: no HTTP task, and the shell loop may be blocked inside the serial
    // HTTP probe, so dispatch synchronously here.
    const uint32_t t0 = millis();
    const char* busyGroup = "";
    const char* owner = divrt::owner();
    if (owner && strcmp(owner, "legacy") == 0) {
      code = divcore::BUSY;
      busyGroup = "legacy";
      snprintf(why, sizeof why, "legacy");
    }
    if (code == divcore::OK) code = divsvc::dispatch(cmd, why, sizeof why, &busyGroup);
    if (code != divcore::OK) ++divcore::state().counters.cmd_reject;
    const divcore::ToolDef* td = divcore::findTool(cmd.tool);
    const divcore::ActionDef* ad = td ? divcore::findAction(*td, cmd.action) : nullptr;
    const int accepted = (!(ad && ad->stop) && code == divcore::OK) ? 1 : 0;
    divcore::Json j2(body, sizeof body);
    const size_t n = divcore::ackJson(j2, cmd, code, accepted, busyGroup,
                                      millis() - t0, why);
    sendRawJson(s, httpStatusFor(code), body, n, nullptr);
    if (code == divcore::OK) wake();
    closeReq(s);
    return;
  }
  PendingCmd p{};
  p.slot = static_cast<uint8_t>(&s - s_req);
  p.cmd = cmd;
  if (!s_qCmd || xQueueSend(s_qCmd, &p, 0) != pdTRUE) {
    sendError(s, 503, "queue_full");
    return;
  }
  s.state = 3;
  s.queuedMs = millis();
}

void shellPumpInternal() {
  if (!s_qCmd || !s_qAck) return;
  PendingCmd p;
  if (xQueueReceive(s_qCmd, &p, 0) != pdTRUE) return;
  const uint32_t t0 = millis();
  char why[64] = "";
  const char* busyGroup = "";
  uint16_t code = divcore::OK;
  const char* owner = divrt::owner();
  if (owner && strcmp(owner, "legacy") == 0) {
    code = divcore::BUSY;
    busyGroup = "legacy";
    snprintf(why, sizeof why, "legacy");
  }
  if (code == divcore::OK) code = divsvc::dispatch(p.cmd, why, sizeof why, &busyGroup);
  if (code != divcore::OK) ++divcore::state().counters.cmd_reject;
  const divcore::ToolDef* td = divcore::findTool(p.cmd.tool);
  const divcore::ActionDef* ad = td ? divcore::findAction(*td, p.cmd.action) : nullptr;
  const int accepted = (!(ad && ad->stop) && code == divcore::OK) ? 1 : 0;
  CmdAck a{};
  a.slot = p.slot;
  a.code = code;
  a.accepted = static_cast<uint8_t>(accepted);
  a.ms = static_cast<uint16_t>(millis() - t0);
  snprintf(a.busy, sizeof a.busy, "%s", busyGroup);
  snprintf(a.why, sizeof a.why, "%s", why);
  divcore::Json j(a.body, sizeof a.body);
  a.len = static_cast<uint16_t>(divcore::ackJson(j, p.cmd, code, a.accepted, a.busy, a.ms, a.why));
  if (xQueueSend(s_qAck, &a, 0) != pdTRUE) Serial.println("[http] ack queue full");
  if (code == divcore::OK) wake();
}

void drainAcks() {
  if (!s_qAck) return;
  CmdAck a;
  while (xQueueReceive(s_qAck, &a, 0) == pdTRUE) {
    if (a.slot >= kMaxReq) continue;
    ReqSlot& s = s_req[a.slot];
    if (s.state != 3) continue;
    sendRawJson(s, httpStatusFor(a.code), a.body, a.len, nullptr);
    closeReq(s);
  }
}


// ── routing ─────────────────────────────────────────────────────────────────
// Minimal string-field reader for the small POST bodies (ssid/pass). The cmd
// path has its own parser; these two endpoints only need two fields.
bool jsonStringField(const char* body, const char* key, char* out, size_t cap) {
  if (!body || !key || !out || cap < 1) return false;
  char pat[32];
  const int pn = snprintf(pat, sizeof pat, "\"%s\"", key);
  if (pn <= 0 || pn >= static_cast<int>(sizeof pat)) return false;
  const char* p = strstr(body, pat);
  if (!p) return false;
  p += strlen(pat);
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
  if (*p != ':') return false;
  ++p;
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
  if (*p != '"') return false;
  ++p;
  size_t n = 0;
  while (*p && *p != '"') {
    char c = *p++;
    if (c == '\\' && *p) {
      const char e = *p++;
      if (e == 'n') c = '\n';
      else if (e == 'r') c = '\r';
      else if (e == 't') c = '\t';
      else c = e;
    }
    if (n + 1 >= cap) return false;
    out[n++] = c;
  }
  if (*p != '"') return false;
  out[n] = '\0';
  return true;
}

void serveWifi(ReqSlot& s, const Parsed& r) {
  const char* body = s.buf + r.hdrEnd;
  char ssid[33] = {0};
  char pass[65] = {0};
  if (!jsonStringField(body, "ssid", ssid, sizeof ssid)) {
    sendError(s, 400, "ssid");
    return;
  }
  if (!jsonStringField(body, "pass", pass, sizeof pass)) pass[0] = '\0';
  char why[16] = "";
  if (!divnet::join(ssid, pass, why, sizeof why)) {
    sendError(s, 400, why[0] ? why : "join");
    return;
  }
  const char* out = "{\"ok\":1,\"connecting\":1}";
  sendRawJson(s, 200, out, strlen(out), nullptr);
}

void serveWifiClear(ReqSlot& s) {
  // Answer before tearing the interface down: disconnect() drops AP clients and
  // would otherwise kill this socket before the body is written.
  const char* out = "{\"ok\":1,\"ap\":1}";
  sendRawJson(s, 200, out, strlen(out), nullptr);
  divnet::clear();
}

void serveSse(ReqSlot& s, const Parsed& r) {
  uint32_t since = 0;
  const bool hasSince = sinceOf(r, s.buf, &since);
  if (s_sseCount >= kMaxSse) evictOldestSse();

  int idx = -1;
  for (int i = 0; i < kMaxSse; ++i)
    if (!s_sse[i].used) {
      idx = i;
      break;
    }
  if (idx < 0) {
    sendError(s, 503, "sse_full");
    return;
  }

  if (!sendChunkedHead(s.c, "text/event-stream", true)) {
    closeReq(s);
    return;
  }

  char hello[512];
  const size_t hn = compactHello(hello, sizeof hello);
  if (!hn) {
    closeReq(s);
    return;
  }

  SseSlot& ss = s_sse[idx];
  ss.c = s.c;
  s.c = WiFiClient();  // hand the socket to the SSE slot without closing it
  s.state = 0;
  s.len = 0;
  ss.used = 1;
  ++s_sseCount;
  divrt::setTransportClient(1);
  const uint32_t now = millis();
  ss.connectMs = now;
  ss.lastStateMs = now - kStateIdleMs;  // initial snapshot on the next tick
  ss.lastEventMs = now - kTickEventMs;
  ss.lastPingMs = now;
  ss.cursor = hasSince ? since : latestEventSeq();

  if (!sseFrame(ss, hello, hn)) closeSse(ss, true);
}

void handleRequest(ReqSlot& s, const Parsed& r) {
  const bool isGet = strcmp(r.method, "GET") == 0;
  const bool isPost = strcmp(r.method, "POST") == 0;
  const bool isOptions = strcmp(r.method, "OPTIONS") == 0;

  if (isOptions) {
    sendOptions(s);
    return;
  }
  if (isGet) {
    if (strcmp(r.path, "/") == 0) return servePage(s);
    if (strcmp(r.path, "/favicon.ico") == 0) {
      sendHead(s.c, 204, "text/plain", 0, nullptr, false);
      closeReq(s);
      return;
    }
    if (strcmp(r.path, "/api/hello") == 0) return serveHello(s, r);
    if (strcmp(r.path, "/api/state") == 0) return serveState(s);
    if (strcmp(r.path, "/api/tools") == 0) return serveTools(s, r);
    if (strcmp(r.path, "/api/rows") == 0) return serveRows(s, r);
    if (strcmp(r.path, "/api/events") == 0) return serveEvents(s, r);
    if (strcmp(r.path, "/api/sse") == 0) return serveSse(s, r);
  }
  if (isPost && strcmp(r.path, "/api/cmd") == 0) return serveCmd(s, r);
  if (isPost && strcmp(r.path, "/api/wifi") == 0) return serveWifi(s, r);
  if (isPost && strcmp(r.path, "/api/wifi/clear") == 0) return serveWifiClear(s);

  const bool knownApi = strncmp(r.path, "/api/", 5) == 0;
  const bool knownSse = strcmp(r.path, "/api/sse") == 0;
  if (knownApi && !knownSse && !isGet && !isPost && !isOptions) {
    sendError(s, 405, "method");
    return;
  }
  sendError(s, 404, "not_found");
}

// ── request parsing ─────────────────────────────────────────────────────────
size_t findHeaderEnd(const char* b, size_t n) {
  for (size_t i = 3; i < n; ++i) {
    if (b[i - 3] == '\r' && b[i - 2] == '\n' && b[i - 1] == '\r' && b[i] == '\n')
      return i + 1;
  }
  return 0;
}

bool parseHead(const char* b, size_t n, Parsed* p) {
  memset(p, 0, sizeof *p);
  size_t i = 0;
  while (i < n && b[i] == ' ') ++i;
  size_t m = 0;
  while (i < n && b[i] != ' ' && b[i] != '\r' && m + 1 < sizeof p->method)
    p->method[m++] = b[i++];
  p->method[m] = '\0';
  while (i < n && b[i] == ' ') ++i;
  char target[192];
  size_t t = 0;
  while (i < n && b[i] != ' ' && b[i] != '\r' && t + 1 < sizeof target)
    target[t++] = b[i++];
  target[t] = '\0';
  if (!m || !t) return false;
  const char* q = strchr(target, '?');
  const size_t plen = q ? static_cast<size_t>(q - target) : t;
  if (plen + 1 >= sizeof p->path) return false;
  memcpy(p->path, target, plen);
  p->path[plen] = '\0';
  if (q) {
    size_t qn = strlen(q + 1);
    if (qn + 1 >= sizeof p->query) qn = sizeof p->query - 2;
    memcpy(p->query, q + 1, qn);
    p->query[qn] = '\0';
  }
  p->hdrEnd = n;
  return true;
}

// 0 = ok, otherwise an HTTP status.
int parseContentLength(const char* b, size_t hdrEnd, size_t* out) {
  char v[16];
  if (!headerValue(b, hdrEnd, "content-length", v, sizeof v)) {
    *out = 0;
    return 0;
  }
  if (!v[0]) return 400;
  char* end = nullptr;
  const unsigned long n = strtoul(v, &end, 10);
  if (end == v || *end != '\0') return 400;
  if (n > kBodyMax) return 413;
  *out = static_cast<size_t>(n);
  return 0;
}

void readAndHandle(ReqSlot& s, uint32_t now) {
  if (s.state != 1) return;

  const int avail = s.c.available();
  if (avail > 0) {
    size_t want = static_cast<size_t>(avail);
    if (want > 512) want = 512;
    const size_t room = sizeof(s.buf) - s.len;
    if (want > room) want = room;
    if (want) {
      const int got = s.c.read(reinterpret_cast<uint8_t*>(s.buf) + s.len, want);
      if (got > 0) {
        s.len += static_cast<size_t>(got);
        s.lastRxMs = now;
      }
    }
  }

  if (s.len == 0) {
    if (now - s.startMs > kIdleTimeoutMs) closeReq(s);
    return;
  }

  const size_t hdrEnd = findHeaderEnd(s.buf, s.len);
  if (!hdrEnd) {
    if (s.len >= kHdrMax) {
      sendError(s, 431, "header_too_large");
    } else if (now - s.lastRxMs > kReadTimeoutMs) {
      sendError(s, 408, "timeout");
    }
    return;
  }
  if (hdrEnd > kHdrMax) {
    sendError(s, 431, "header_too_large");
    return;
  }

  Parsed r;
  if (!parseHead(s.buf, hdrEnd, &r)) {
    sendError(s, 400, "bad_request");
    return;
  }
  size_t bodyLen = 0;
  const int clErr = parseContentLength(s.buf, hdrEnd, &bodyLen);
  if (clErr) {
    sendError(s, clErr, clErr == 413 ? "body_too_large" : "bad_content_length");
    return;
  }
  const size_t total = hdrEnd + bodyLen;
  if (total > sizeof(s.buf) - 1) {
    sendError(s, 413, "body_too_large");
    return;
  }
  if (s.len < total) {
    if (now - s.lastRxMs > kReadTimeoutMs) sendError(s, 408, "timeout");
    return;
  }
  s.buf[total] = '\0';
  r.contentLen = bodyLen;
  handleRequest(s, r);
}

void acceptClients(uint32_t now) {
  for (;;) {
    int slot = -1;
    for (int i = 0; i < kMaxReq; ++i)
      if (s_req[i].state == 0) {
        slot = i;
        break;
      }
    if (slot < 0) return;
    WiFiClient c = s_server.available();
    if (c.fd() < 0) return;
    ReqSlot& s = s_req[slot];
    s.c = c;
    s.c.setNoDelay(true);
    s.c.setTimeout(500);
    s.state = 1;
    s.startMs = now;
    s.lastRxMs = now;
    s.len = 0;
  }
}

}  // namespace

void begin() {
  if (s_listening) return;
  if (!s_qCmd) s_qCmd = xQueueCreate(4, sizeof(PendingCmd));
  if (!s_qAck) s_qAck = xQueueCreate(4, sizeof(CmdAck));
  s_server.begin();
  if (!s_server) {
    Serial.printf("[http] listen :80 failed\n");
    return;
  }
  s_listening = true;
  Serial.printf("[http] listening :80 (max %d req, %d sse)\n", kMaxReq, kMaxSse);
}

void shellPump() { shellPumpInternal(); }

void tick() {
  if (!s_listening) return;
  const uint32_t now = millis();
  const uint32_t start = micros();

  drainAcks();
  sseTick(now);
  acceptClients(now);

  for (int i = 0; i < kMaxReq; ++i) {
    if (s_req[i].state == 3) {
      if (now - s_req[i].queuedMs > 5000) {
        sendError(s_req[i], 504, "cmd_timeout");
        closeReq(s_req[i]);
      }
      continue;
    }
    if (s_req[i].state == 2) {
      pageTick(s_req[i]);
      if (static_cast<uint32_t>(micros() - start) > kTickBudgetUs) break;
      continue;
    }
    readAndHandle(s_req[i], now);
    if (static_cast<uint32_t>(micros() - start) > kTickBudgetUs) break;
  }
}

void stop() {
  for (int i = 0; i < kMaxReq; ++i) closeReq(s_req[i]);
  for (int i = 0; i < kMaxSse; ++i) closeSse(s_sse[i], false);
  s_sseCount = 0;
  s_server.stop();
  s_listening = false;
  s_wake = false;
  Serial.printf("[http] stopped\n");
}

void wake() { s_wake = true; }

int sseClients() { return s_sseCount; }

}  // namespace divhttp
