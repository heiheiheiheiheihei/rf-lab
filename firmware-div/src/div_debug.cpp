#include "div_debug.h"

#include "div_http.h"
#include "div_services.h"
#include "div_rt.h"
#include "div_net.h"

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_shell.h"

extern TFT_eSPI tft;

namespace divdebug {
namespace {

char s_line[256];
size_t s_len = 0;

void snap() {
  const int16_t W = 240;
  const int16_t H = 320;
  Serial.printf("SNAP %d %d\n", W, H);
  uint16_t row[W];
  uint16_t run = 0;
  uint32_t count = 0;
  bool first = true;
  for (int16_t y = 0; y < H; ++y) {
    tft.readRect(0, y, W, 1, row);
    for (int16_t x = 0; x < W; ++x) {
      // readRect() returns ILI9341 16-bit data with the bytes swapped; undo it
      // so the host sees plain RGB565 matching ui_tokens.h.
      const uint16_t raw = row[x];
      const uint16_t px = static_cast<uint16_t>((raw >> 8) | (raw << 8));
      if (first) {
        run = px;
        count = 1;
        first = false;
      } else if (px == run && count < 65535) {
        ++count;
      } else {
        Serial.printf("%04X%04X\n", run, static_cast<unsigned>(count));
        run = px;
        count = 1;
      }
    }
    if ((y & 63) == 63) delay(1);
  }
  if (!first) Serial.printf("%04X%04X\n", run, static_cast<unsigned>(count));
  Serial.println("SNAP END");
}

// Loopback HTTP client: proves the console endpoints on-device without a phone
// on the AP. Two constraints shape this hook:
//   1. console and client share one thread, so a reader task must drain the
//      socket while tick() pumps the server (the lwIP receive window, ~5.7 KB,
//      is smaller than hello/tools);
//   2. Serial at 115200 is ~11.5 KB/s, far slower than the server's 50 ms write
//      budget - printing straight from the reader stalls the TCP window and the
//      server drops the response. The reader therefore only buffers bytes; the
//      main loop prints them after the exchange, at its own pace.
struct ProbeCtx {
  WiFiClient* c;
  char* out;
  size_t cap;
  volatile bool stop;
  volatile bool exited;
  volatile size_t total;
};

void probeReader(void* arg) {
  ProbeCtx* p = static_cast<ProbeCtx*>(arg);
  uint8_t buf[256];
  while (!p->stop) {
    const int n = p->c->available() ? p->c->read(buf, sizeof buf) : 0;
    if (n <= 0) {
      if (!p->c->connected()) break;
      vTaskDelay(2 / portTICK_PERIOD_MS);
      continue;
    }
    const size_t room = p->total < p->cap ? p->cap - p->total : 0;
    const size_t take = (static_cast<size_t>(n) < room) ? static_cast<size_t>(n) : room;
    if (take) memcpy(p->out + p->total, buf, take);
    p->total += static_cast<size_t>(n);
  }
  p->exited = true;
  vTaskDelete(nullptr);
}

// Streaming de-chunker for /api/hello: the 12.4 KB body does not fit the
// probe's heap buffer under fragmentation, but it is written in ~250 B chunks
// and Serial at 115200 keeps up with the console's 50 ms chunk budget.
struct StreamCtx {
  WiFiClient* c;
  volatile bool stop;
  volatile bool exited;
  volatile size_t total;
};

void probeReaderChunked(void* arg) {
  StreamCtx* p = static_cast<StreamCtx*>(arg);
  enum St { HEAD, SIZE, DATA, CRLF } st = HEAD;
  char line[24];
  size_t ll = 0;
  size_t need = 0;
  char h0 = 0, h1 = 0, h2 = 0, h3 = 0;
  uint8_t buf[128];
  while (!p->stop) {
    const int n = p->c->available() ? p->c->read(buf, sizeof buf) : 0;
    if (n <= 0) {
      if (!p->c->connected()) break;
      vTaskDelay(2 / portTICK_PERIOD_MS);
      continue;
    }
    for (int i = 0; i < n; ++i) {
      const char ch = static_cast<char>(buf[i]);
      p->total += 1;
      if (st == HEAD) {
        Serial.write(static_cast<uint8_t>(ch));
        h0 = h1; h1 = h2; h2 = h3; h3 = ch;
        if (h0 == '\r' && h1 == '\n' && h2 == '\r' && h3 == '\n') {
          st = SIZE;
          ll = 0;
        }
      } else if (st == SIZE) {
        if (ch == '\n') {
          if (ll && line[ll - 1] == '\r') --ll;
          line[ll] = '\0';
          need = strtoul(line, nullptr, 16);
          ll = 0;
          if (need == 0) {
            p->stop = true;
            break;
          }
          st = DATA;
        } else if (ll + 1 < sizeof line) {
          line[ll++] = ch;
        }
      } else if (st == DATA) {
        Serial.write(static_cast<uint8_t>(ch));
        if (--need == 0) st = CRLF;
      } else {  // CRLF after chunk data
        if (ch == '\n') st = SIZE;
      }
    }
  }
  p->exited = true;
  vTaskDelete(nullptr);
}

bool pumpProbeChunked(WiFiClient& c, uint32_t budgetMs, size_t* total) {
  StreamCtx ctx = {&c, false, false, 0};
  if (xTaskCreate(probeReaderChunked, "divprobe2", 3072, &ctx, 5, nullptr) != pdPASS)
    return false;
  const uint32_t start = millis();
  while (!ctx.exited && millis() - start < budgetMs) {
    if (!divrt::httpTaskActive()) divhttp::tick();  // AP mode: HTTP runs on this loop
    delay(1);
  }
  ctx.stop = true;
  const uint32_t waitStart = millis();
  while (!ctx.exited && millis() - waitStart < 1000) delay(5);
  *total = ctx.total;
  return true;
}

// Pump the console until the peer closes or the budget expires.
bool pumpProbe(WiFiClient& c, char* out, size_t cap, uint32_t budgetMs, size_t* total) {
  ProbeCtx ctx = {&c, out, cap, false, false, 0};
  if (xTaskCreate(probeReader, "divprobe", 3072, &ctx, 5, nullptr) != pdPASS) return false;
  const uint32_t start = millis();
  while (!ctx.exited && millis() - start < budgetMs) {
    if (!divrt::httpTaskActive()) divhttp::tick();  // AP mode: HTTP runs on this loop
    delay(1);
  }
  ctx.stop = true;
  const uint32_t waitStart = millis();
  while (!ctx.exited && millis() - waitStart < 1000) delay(5);
  *total = ctx.total;
  return true;
}

void httpProbe(const char* method, const char* path, const char* body) {
  WiFiClient c;
  if (!c.connect(WiFi.softAPIP(), 80)) {
    Serial.println("HTTP ERR connect");
    return;
  }
  c.print(method);
  c.print(' ');
  c.print(path);
  c.print(" HTTP/1.0\r\nHost: div\r\nConnection: close\r\n");
  if (body && body[0]) {
    c.print("Content-Type: application/json\r\nContent-Length: ");
    c.print(strlen(body));
    c.print("\r\n\r\n");
    c.print(body);
  } else {
    c.print("\r\n");
  }
  Serial.println("HTTP BEGIN");
  if (strstr(path, "/api/hello") != nullptr) {
    // Streamed/de-chunked straight to the UART: no 16 KB allocation.
    size_t total = 0;
    if (!pumpProbeChunked(c, 20000, &total)) Serial.println("HTTP ERR task");
    Serial.printf("\nHTTP END %u bytes\n", static_cast<unsigned>(total));
    c.stop();
    return;
  }
  // Only /api/hello is ~13 KB; everything else (state/events/tools page/cmd ack)
  // fits 8 KB. Asking for 16 KB during a radio session succeeds rarely and then
  // every poll in the acceptance script would fail with HTTP ERR oom, so size
  // the probe buffer by path.
  const bool big = strstr(path, "/api/hello") != nullptr;
  size_t cap = big ? 16384 : 8192;
  char* out = static_cast<char*>(malloc(cap + 1));
  if (!out) { cap = big ? 8192 : 4096; out = static_cast<char*>(malloc(cap + 1)); }
  if (!out) { cap = 2048; out = static_cast<char*>(malloc(cap + 1)); }
  size_t total = 0;
  if (!out) {
    Serial.println("HTTP ERR oom");
  } else if (!pumpProbe(c, out, cap, 8000, &total)) {
    Serial.println("HTTP ERR task");
  }
  if (out) {
    const size_t shown = total < cap ? total : cap;
    out[shown] = '\0';
    char* body = strstr(out, "\r\n\r\n");
    if (body && strstr(out, "Transfer-Encoding: chunked")) {
      // /api/tools answers with chunked framing; print the decoded body so the
      // host-side parser sees a normal JSON document (headers unchanged).
      body += 4;
      Serial.write(reinterpret_cast<const uint8_t*>(out),
                   static_cast<size_t>(body - out));
      char* p = body;
      char* end = out + shown;
      while (p < end) {
        char* lineEnd = strstr(p, "\r\n");
        if (!lineEnd) break;
        char* parseEnd = nullptr;
        const unsigned long sz = strtoul(p, &parseEnd, 16);
        if (parseEnd == p) break;
        p = lineEnd + 2;
        if (sz == 0) break;
        size_t take = static_cast<size_t>(sz);
        if (p + take > end) take = static_cast<size_t>(end - p);
        Serial.write(reinterpret_cast<const uint8_t*>(p), take);
        p += sz + 2;
      }
    } else {
      Serial.write(reinterpret_cast<const uint8_t*>(out), shown);
    }
    if (total > shown) Serial.println("\nHTTP TRUNC");
    free(out);
  }
  Serial.printf("\nHTTP END %u bytes\n", static_cast<unsigned>(total));
  c.stop();
}

void httpSse(uint32_t seconds) {
  WiFiClient c;
  if (!c.connect(WiFi.softAPIP(), 80)) {
    Serial.println("SSE ERR connect");
    return;
  }
  c.print("GET /api/sse HTTP/1.0\r\nHost: div\r\nAccept: text/event-stream\r\n\r\n");
  Serial.println("SSE BEGIN");
  size_t cap = 8192;
  char* out = static_cast<char*>(malloc(cap));
  if (!out) { cap = 4096; out = static_cast<char*>(malloc(cap)); }
  if (!out) { cap = 2048; out = static_cast<char*>(malloc(cap)); }
  size_t total = 0;
  if (!out) {
    Serial.println("SSE ERR oom");
  } else if (!pumpProbe(c, out, cap, seconds * 1000u, &total)) {
    Serial.println("SSE ERR task");
  }
  if (out) {
    // Re-shape the raw event stream as one "SSE <line>" per line for the host
    // parser; the chunked framing lines are harmless extra lines.
    size_t lineStart = 0;
    const size_t shown = total < cap ? total : cap;
    for (size_t i = 0; i < shown; ++i) {
      if (out[i] == '\n') {
        out[i] = '\0';
        if (i > lineStart) Serial.printf("SSE %s\n", out + lineStart);
        lineStart = i + 1;
      }
    }
    free(out);
  }
  Serial.println("SSE END");
  c.stop();
}

// Hex dump of a short /api/sse session: the line-oriented text hook above
// truncates JSON frames longer than its 256-byte line buffer, so a host-side
// browser tunnel reads the raw chunked stream this way and de-chunks it.
void httpSseHex(uint32_t seconds, uint32_t since) {
  WiFiClient c;
  if (!c.connect(WiFi.softAPIP(), 80)) {
    Serial.println("SSEHEX ERR connect");
    return;
  }
  char path[48];
  if (since)
    snprintf(path, sizeof path, "/api/sse?since=%lu", static_cast<unsigned long>(since));
  else
    snprintf(path, sizeof path, "/api/sse");
  c.print("GET ");
  c.print(path);
  c.print(" HTTP/1.0\r\nHost: div\r\nAccept: text/event-stream\r\n\r\n");
  const size_t cap = 8192;  // 1-2 s of SSE; 16 KB malloc fails under heap pressure
  char* out = static_cast<char*>(malloc(cap + 1));
  size_t total = 0;
  if (!out) {
    Serial.println("SSEHEX ERR oom");
    c.stop();
    return;
  }
  if (!pumpProbe(c, out, cap, seconds * 1000u, &total)) Serial.println("SSEHEX ERR task");
  Serial.println("SSEHEX BEGIN");
  const size_t shown = total < cap ? total : cap;
  for (size_t i = 0; i < shown; i += 64) {
    Serial.print("SH ");
    for (size_t j = i; j < shown && j < i + 64; ++j)
      Serial.printf("%02x", static_cast<unsigned char>(out[j]));
    Serial.println();
  }
  Serial.println("SSEHEX END");
  free(out);
  c.stop();
}

void netJoin(const char* ssid, const char* pass) {
  if (!ssid || !ssid[0]) {
    Serial.println("NET ERR usage");
    return;
  }
  char why[16] = "";
  if (!divnet::join(ssid, pass, why, sizeof why)) {
    Serial.printf("NET ERR %s\n", why[0] ? why : "join");
    return;
  }
  const uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(100);
  Serial.printf("NET sta=%s connected=%d ip=%s rssi=%d\n", ssid,
                WiFi.status() == WL_CONNECTED ? 1 : 0,
                WiFi.localIP().toString().c_str(), static_cast<int>(WiFi.RSSI()));
}

void netInfo() {
  Serial.printf("NET mode=%d ap=%d ap_ip=%s sta=%d sta_ip=%s rssi=%d\n",
                static_cast<int>(WiFi.getMode()), WiFi.softAPgetStationNum() > 0,
                WiFi.softAPIP().toString().c_str(), WiFi.status() == WL_CONNECTED,
                WiFi.localIP().toString().c_str(), static_cast<int>(WiFi.RSSI()));
}

void info() {
  char buf[160];
  shellInfo(buf, sizeof buf);
  Serial.printf("UI %s\n", buf);
}

void handle(char* cmd) {
  // cmd is a mutable NUL-terminated line.
  while (*cmd == ' ') ++cmd;
  if (strcmp(cmd, "UI PING") == 0) {
    Serial.println("UI PONG");
  } else if (strcmp(cmd, "UI INFO") == 0) {
    info();
  } else if (strcmp(cmd, "UI HOME") == 0) {
    shellHome();
    Serial.println("UI OK home");
  } else if (strcmp(cmd, "UI SNAP") == 0) {
    snap();
  } else if (strncmp(cmd, "UI KEY ", 7) == 0) {
    const char* k = cmd + 7;
    char key = 0;
    if (strcmp(k, "UP") == 0) key = 'U';
    else if (strcmp(k, "DOWN") == 0) key = 'D';
    else if (strcmp(k, "LEFT") == 0) key = 'L';
    else if (strcmp(k, "RIGHT") == 0) key = 'R';
    else if (strcmp(k, "SELECT") == 0) key = 'S';
    if (key) {
      shellInjectKey(key);
      Serial.printf("UI OK key %c\n", key);
    } else {
      Serial.println("UI ERR key");
    }
  } else if (strncmp(cmd, "UI TAP ", 7) == 0) {
    int x = 0, y = 0;
    if (sscanf(cmd + 7, "%d %d", &x, &y) == 2) {
      shellInjectTap(static_cast<int16_t>(x), static_cast<int16_t>(y));
      Serial.printf("UI OK tap %d %d\n", x, y);
    } else {
      Serial.println("UI ERR tap");
    }
  } else if (strcmp(cmd, "NET INFO") == 0) {
    netInfo();
  } else if (strcmp(cmd, "NET NVSTEST") == 0) {
    divnet::nvsTest();
  } else if (strcmp(cmd, "NET CLEAR") == 0) {
    divnet::clear();
    Serial.println("NET cleared -> AP only");
  } else if (strncmp(cmd, "NET JOIN ", 9) == 0) {
    char ssid[33] = {0}, pass[65] = {0};
    if (sscanf(cmd + 9, "%32s %64s", ssid, pass) >= 1) netJoin(ssid, pass);
    else Serial.println("NET ERR args");
  } else if (strncmp(cmd, "HTTP GET ", 9) == 0) {
    httpProbe("GET", cmd + 9, "");
  } else if (strncmp(cmd, "HTTP POST ", 10) == 0) {
    const char* rest = cmd + 10;
    const char* sp = strchr(rest, ' ');
    if (!sp) {
      Serial.println("HTTP ERR body");
    } else {
      char path[64];
      const size_t n = static_cast<size_t>(sp - rest);
      if (n >= sizeof path) {
        Serial.println("HTTP ERR path");
      } else {
        memcpy(path, rest, n);
        path[n] = '\0';
        httpProbe("POST", path, sp + 1);
      }
    }
  } else if (strncmp(cmd, "HTTP SSE", 8) == 0) {
    const uint32_t secs = (cmd[8] == ' ') ? static_cast<uint32_t>(atoi(cmd + 9)) : 3u;
    httpSse(secs ? secs : 3u);
  } else if (strcmp(cmd, "SUBGHZ EDGES") == 0) {
    divsvc::subghzDebugEdges();
  } else if (strcmp(cmd, "SUBGHZ TXTEST") == 0) {
    divsvc::subghzDebugTx();
  } else if (strncmp(cmd, "SUBGHZ CODE ", 12) == 0) {
    divsvc::subghzDebugCode(cmd + 12);
  } else if (strncmp(cmd, "SUBGHZ READ ", 12) == 0) {
    divsvc::subghzDebugRead(cmd + 12);
  } else if (strncmp(cmd, "SUBGHZ SAVE ", 12) == 0) {
    divsvc::subghzDebugSave(cmd + 12);
  } else if (strncmp(cmd, "SSE HEX", 7) == 0) {
    unsigned secs = 3, since = 0;
    if (cmd[7] == ' ') sscanf(cmd + 8, "%u %u", &secs, &since);
    httpSseHex(secs ? secs : 3u, since);
  } else if (strncmp(cmd, "UI TOOL ", 8) == 0) {
    if (shellOpenTool(cmd + 8)) Serial.printf("UI OK tool %s\n", cmd + 8);
    else Serial.println("UI ERR tool");
  } else if (cmd[0]) {
    Serial.printf("UI ERR cmd %s\n", cmd);
  }
}

}  // namespace

void tick() {
  if (!shellActive()) {
    s_len = 0;
    return;
  }
  while (Serial.available()) {
    const char c = static_cast<char>(Serial.read());
    if (c == '\n' || c == '\r') {
      if (s_len) {
        s_line[s_len] = '\0';
        handle(s_line);
        s_len = 0;
      }
    } else if (s_len + 1 < sizeof s_line) {
      s_line[s_len++] = c;
    }
  }
}

}  // namespace divdebug
