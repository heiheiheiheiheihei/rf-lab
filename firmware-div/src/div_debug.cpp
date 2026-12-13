#include "div_debug.h"

#include "div_services.h"
#include "div_ble.h"

#include <Arduino.h>
#include <TFT_eSPI.h>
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

void info() {
  char buf[160];
  shellInfo(buf, sizeof buf);
  Serial.printf("UI %s\n", buf);
  Serial.printf("BLE conn=%d mtu=%u adv=%d heap=%u\n", divble::connected() ? 1 : 0,
                static_cast<unsigned>(divble::mtu()), divble::advertising() ? 1 : 0,
                static_cast<unsigned>(ESP.getFreeHeap()));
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
  } else if (strcmp(cmd, "BLE INFO") == 0) {
    Serial.printf("BLE conn=%d mtu=%u itvl=%ums q=%lu drop=%lu adv=%d heap=%u\n",
                  divble::connected() ? 1 : 0,
                  static_cast<unsigned>(divble::mtu()),
                  static_cast<unsigned>(divble::connIntervalMs()),
                  static_cast<unsigned long>(divble::txQueued()),
                  static_cast<unsigned long>(divble::txDropped()),
                  divble::advertising() ? 1 : 0,
                  static_cast<unsigned>(ESP.getFreeHeap()));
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
