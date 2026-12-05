// TFT shell skeleton for ESP32-DIV V2 (R3/R4 step 1).
// Navigation only: home 3x3 grid -> category list (5 rows/page) -> tool detail
// -> one-way OPEN LEGACY handoff. Tools/caps come from DIV_TOOLS (49 entries);
// no radio driver or legacy feature code is touched here.
#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include <TFT_eSPI.h>

#include "SettingsStore.h"
#include "config.h"
#include "Touchscreen.h"
#include "div_tools.h"
#include "shared.h"
#include "ui_shell.h"
#include "ui_tokens.h"
#include "utils.h"

extern TFT_eSPI tft;
extern int current_submenu_index;
extern bool sdCardPresent;  // utils.cpp, SD_CD presence latch

namespace {

constexpr int16_t kScreenW = 240;
constexpr int16_t kScreenH = 320;
constexpr int16_t kStatusH = 18;
constexpr int16_t kFooterY = kScreenH - 48 - 4;  // 268
constexpr int16_t kFooterH = 48;
constexpr int16_t kRowH = 40;
constexpr int kRowsPerPage = 5;
constexpr uint32_t kBtnDebounceMs = 200;
constexpr uint32_t kTouchLockMs = 700;
constexpr uint32_t kReleaseStableMs = 350;

static_assert(DIV_TOOL_COUNT == 49, "shell expects the 49-tool registry");

enum class Screen : uint8_t { Home, Category, Detail };

struct CatDef { const char* id; const char* label; };
// Eight tool categories, docs/06-div-ui-contract.md §5.3.1.
const CatDef kCats[] = {
    {"wifi", "WiFi"}, {"nrf", "2.4G"},     {"ble", "BLE"}, {"subghz", "SubGHz"},
    {"ir", "IR"},     {"rfid", "RFID"},    {"gps", "GPS"}, {"sys", "SYS"},
};
constexpr int kCatCount = static_cast<int>(sizeof(kCats) / sizeof(kCats[0]));
constexpr int kHomeTiles = kCatCount + 1;  // ninth tile = LEGACY

struct Rect {
  int16_t x, y, w, h;
  bool hit(int16_t px, int16_t py) const {
    return px >= x && px < x + w && py >= y && py < y + h;
  }
};

Screen s_screen = Screen::Home;
bool s_active = false;
int s_cat = 0;
int s_page = 0;
int s_focus = 0;
int s_tool = -1;
bool s_touchHeld = false;
uint32_t s_lastAction = 0;
uint32_t s_touchUpAt = 0;

// ── drawing helpers ─────────────────────────────────────────────────────────

void textAt(int16_t x, int16_t y, uint8_t font, uint16_t fg, uint16_t bg,
            uint8_t datum, const char* s) {
  tft.setTextDatum(datum);
  tft.setTextFont(font);
  tft.setTextColor(fg, bg);
  tft.drawString(s, x, y);
}

// Square corners + 1px stroke per DIV style rules (no round rects).
void panel(const Rect& r, uint16_t border, uint16_t fill) {
  tft.fillRect(r.x, r.y, r.w, r.h, fill);
  tft.drawRect(r.x, r.y, r.w, r.h, border);
}

// 16px corner badge: keeps list rows/tiles visually anchored.
void cornerBadge(const Rect& r, uint16_t color) {
  tft.fillRect(r.x + r.w - 16, r.y + 2, 16, 3, color);
  tft.fillRect(r.x + r.w - 3, r.y + 2, 3, 16, color);
}

void footerButton(const Rect& r, const char* label, bool enabled, bool focused) {
  const uint16_t fill = enabled ? (focused ? DIV_COLOR_PANEL_3 : DIV_COLOR_PANEL) : DIV_COLOR_INK;
  const uint16_t border = enabled ? (focused ? DIV_COLOR_AMBER : DIV_COLOR_LINE_2) : DIV_COLOR_LINE;
  const uint16_t fg = enabled ? (focused ? DIV_COLOR_AMBER_HI : DIV_COLOR_BONE) : DIV_COLOR_MUTED;
  panel(r, border, fill);
  textAt(r.x + r.w / 2, r.y + r.h / 2, 2, fg, fill, MC_DATUM, label);
}

void drawStatusRow() {
  tft.fillRect(0, 0, kScreenW, kStatusH, DIV_COLOR_PANEL);
  tft.drawFastHLine(0, kStatusH - 1, kScreenW, DIV_COLOR_LINE);
  textAt(4, 5, 1, DIV_COLOR_AMBER, DIV_COLOR_PANEL, TL_DATUM, "DIV // SHELL");

  char buf[24];
  snprintf(buf, sizeof buf, "HEAP %uK", static_cast<unsigned>(ESP.getFreeHeap() / 1024));
  tft.setTextDatum(TR_DATUM);
  tft.setTextFont(1);
  tft.setTextColor(DIV_COLOR_KHAKI, DIV_COLOR_PANEL);
  tft.drawString(buf, kScreenW - 4, 5);
  const int16_t heapW = static_cast<int16_t>(tft.textWidth(buf));

  snprintf(buf, sizeof buf, "SD %s", sdCardPresent ? "OK" : "--");
  tft.setTextColor(sdCardPresent ? DIV_COLOR_GREEN : DIV_COLOR_MUTED, DIV_COLOR_PANEL);
  tft.drawString(buf, kScreenW - 12 - heapW, 5);
  tft.setTextDatum(TL_DATUM);
}

// ── registry + static caps snapshot ─────────────────────────────────────────

int catToolCount(int cat) {
  int n = 0;
  for (int i = 0; i < DIV_TOOL_COUNT; ++i)
    if (strcmp(DIV_TOOLS[i].cat, kCats[cat].id) == 0) ++n;
  return n;
}

int catPageCount(int cat) { return (catToolCount(cat) + kRowsPerPage - 1) / kRowsPerPage; }

int toolIndexAt(int cat, int page, int row) {
  int slot = 0;
  for (int i = 0; i < DIV_TOOL_COUNT; ++i) {
    if (strcmp(DIV_TOOLS[i].cat, kCats[cat].id) != 0) continue;
    if (slot / kRowsPerPage == page && slot % kRowsPerPage == row) return i;
    ++slot;
  }
  return -1;
}

int rowsOnPage() {
  int n = 0;
  for (int r = 0; r < kRowsPerPage; ++r)
    if (toolIndexAt(s_cat, s_page, r) >= 0) ++n;
  return n;
}

int rowOfTool(int idx) {
  for (int r = 0; r < kRowsPerPage; ++r)
    if (toolIndexAt(s_cat, s_page, r) == idx) return r;
  return 0;
}

// Known-missing modules are hard-coded false (no caps service yet); SD follows
// the board latch. Everything else in DIV_TOOLS.caps is assumed present.
bool capPresent(const char* cap, size_t len) {
  if (len == 2 && strncmp(cap, "sd", 2) == 0) return sdCardPresent;
  if (len == 3 && strncmp(cap, "gps", 3) == 0) return false;
  if (len == 4 && strncmp(cap, "rfid", 4) == 0) return false;
  if (len == 7 && strncmp(cap, "battery", 7) == 0) return false;
  return true;
}

// True when a cap is missing; `out` lists missing ids for the detail page.
bool capsMissing(const char* caps, char* out, size_t outLen) {
  bool missing = false;
  out[0] = '\0';
  const char* p = caps;
  while (p && *p) {
    const char* comma = strchr(p, ',');
    const size_t len = comma ? static_cast<size_t>(comma - p) : strlen(p);
    if (!capPresent(p, len)) {
      missing = true;
      size_t used = strlen(out);
      if (used + len + 2 < outLen) {
        if (used) out[used++] = ' ';
        memcpy(out + used, p, len);
        out[used + len] = '\0';
      }
    }
    p = comma ? comma + 1 : nullptr;
  }
  return missing;
}

// ── geometry ────────────────────────────────────────────────────────────────

Rect homeTile(int i) {
  return Rect{static_cast<int16_t>(2 + (i % 3) * 79), static_cast<int16_t>(34 + (i / 3) * 96), 77, 92};
}
Rect catRow(int r) { return Rect{4, static_cast<int16_t>(46 + r * 44), 232, kRowH}; }
Rect catFooter(int b) {
  static const int16_t xs[3] = {4, 83, 162};
  return Rect{xs[b], kFooterY, 74, kFooterH};
}
Rect detailFooter(int b) {
  static const int16_t xs[2] = {4, 122};
  return Rect{xs[b], kFooterY, 114, kFooterH};
}

// ── screens ─────────────────────────────────────────────────────────────────

void drawHomeTile(int i, bool focused) {
  const Rect r = homeTile(i);
  const bool legacy = (i == kCatCount);
  const uint16_t fill = focused ? DIV_COLOR_PANEL_2 : DIV_COLOR_PANEL;
  panel(r, focused ? DIV_COLOR_AMBER : (legacy ? DIV_COLOR_AMBER_DEEP : DIV_COLOR_LINE), fill);
  cornerBadge(r, DIV_COLOR_AMBER);
  if (legacy) {
    textAt(r.x + r.w / 2, r.y + 38, 2, DIV_COLOR_AMBER, fill, MC_DATUM, "LEGACY");
    textAt(r.x + r.w / 2, r.y + 56, 1, DIV_COLOR_KHAKI, fill, MC_DATUM, "OLD MENU");
    textAt(r.x + r.w / 2, r.y + 70, 1, DIV_COLOR_MUTED, fill, MC_DATUM, "ONE-WAY");
  } else {
    textAt(r.x + r.w / 2, r.y + 38, 2, DIV_COLOR_BONE, fill, MC_DATUM, kCats[i].label);
    char buf[16];
    snprintf(buf, sizeof buf, "%d TOOLS", catToolCount(i));
    textAt(r.x + r.w / 2, r.y + 58, 1, DIV_COLOR_MUTED, fill, MC_DATUM, buf);
  }
}

void drawHome() {
  tft.fillScreen(DIV_COLOR_BASE);
  drawStatusRow();
  textAt(6, 23, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "SELECT CATEGORY");
  for (int i = 0; i < kHomeTiles; ++i) drawHomeTile(i, s_focus == i);
}

void drawCategoryRow(int r, bool focused) {
  const int idx = toolIndexAt(s_cat, s_page, r);
  if (idx < 0) return;
  const DivToolDef& t = DIV_TOOLS[idx];
  const Rect rr = catRow(r);
  const uint16_t fill = focused ? DIV_COLOR_PANEL_2 : DIV_COLOR_PANEL;
  panel(rr, focused ? DIV_COLOR_AMBER : DIV_COLOR_LINE, fill);
  textAt(rr.x + 8, rr.y + 5, 2, focused ? DIV_COLOR_AMBER_HI : DIV_COLOR_BONE, fill, TL_DATUM, t.name);
  textAt(rr.x + 8, rr.y + 23, 1, DIV_COLOR_MUTED, fill, TL_DATUM, t.id);
  cornerBadge(rr, DIV_COLOR_AMBER);
}

void drawCategoryFooter() {
  footerButton(catFooter(0), "PREV", s_page > 0, false);
  footerButton(catFooter(1), "NEXT", s_page + 1 < catPageCount(s_cat), false);
  footerButton(catFooter(2), "BACK", true, s_focus >= rowsOnPage());
}

void drawCategory() {
  tft.fillScreen(DIV_COLOR_BASE);
  drawStatusRow();
  textAt(6, 22, 2, DIV_COLOR_AMBER, DIV_COLOR_BASE, TL_DATUM, kCats[s_cat].label);

  char buf[24];
  snprintf(buf, sizeof buf, "%d TOOLS", catToolCount(s_cat));
  textAt(74, 27, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, buf);
  snprintf(buf, sizeof buf, "%d/%d", s_page + 1, catPageCount(s_cat));
  textAt(kScreenW - 6, 27, 1, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TR_DATUM, buf);

  for (int r = 0; r < kRowsPerPage; ++r) drawCategoryRow(r, s_focus == r);
  drawCategoryFooter();
}

void drawDetail() {
  const DivToolDef& t = DIV_TOOLS[s_tool];
  tft.fillScreen(DIV_COLOR_BASE);
  drawStatusRow();
  textAt(6, 22, 2, t.danger >= 2 ? DIV_COLOR_RED : DIV_COLOR_BONE, DIV_COLOR_BASE, TL_DATUM, t.name);
  textAt(6, 42, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, t.id);

  char buf[48];
  snprintf(buf, sizeof buf, "CAT  %s", t.cat);
  textAt(6, 58, 1, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TL_DATUM, buf);
  snprintf(buf, sizeof buf, "CAPS %s", t.caps);
  textAt(6, 70, 1, DIV_COLOR_KHAKI, DIV_COLOR_BASE, TL_DATUM, buf);

  char missing[40];
  const bool miss = capsMissing(t.caps, missing, sizeof missing);
  textAt(6, 88, 2, miss ? DIV_COLOR_RED : DIV_COLOR_GREEN, DIV_COLOR_BASE, TL_DATUM,
         miss ? "CAP MISSING" : "CAPS OK");
  if (miss) {
    snprintf(buf, sizeof buf, "NOT PRESENT: %s", missing);
    textAt(6, 108, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, buf);
  }

  if (t.danger >= 2) {
    textAt(6, 124, 1, DIV_COLOR_RED, DIV_COLOR_BASE, TL_DATUM, "AUTHORIZED DEVICES ONLY");
    textAt(6, 138, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "DANGER 2 / IRREVERSIBLE");
  } else if (t.danger == 1) {
    textAt(6, 124, 1, DIV_COLOR_AMBER, DIV_COLOR_BASE, TL_DATUM, "DANGER 1 / TRANSMIT OR WRITE");
  } else {
    textAt(6, 124, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "DANGER 0 / READ ONLY");
  }

  textAt(6, 152, 1, DIV_COLOR_AMBER, DIV_COLOR_BASE, TL_DATUM, "LEGACY PANEL - RUN IN OLD MENU");
  textAt(6, 166, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "OPEN LEGACY IS ONE-WAY;");
  textAt(6, 178, 1, DIV_COLOR_MUTED, DIV_COLOR_BASE, TL_DATUM, "REBOOT TO RETURN TO SHELL");

  footerButton(detailFooter(0), "OPEN LEGACY", true, s_focus == 0);
  footerButton(detailFooter(1), "BACK", true, s_focus == 1);
}

// ── actions ─────────────────────────────────────────────────────────────────

// PCF8574 level read; false when the expander did not initialise.
bool anyPhysicalButtonHeld() {
  return isPhysicalButtonPressed(BTN_UP) || isPhysicalButtonPressed(BTN_DOWN) ||
         isPhysicalButtonPressed(BTN_LEFT) || isPhysicalButtonPressed(BTN_RIGHT) ||
         isPhysicalButtonPressed(BTN_SELECT);
}

// Touch first: TFT_eSPI getTouch with the board calibration from settings()
// (240x320 portrait, Y inverted). If that path never reports a touch, fall back
// permanently to the XPT2046 calibration path the legacy menu already uses.
bool touchDownAt(int& x, int& y) {
  // Use the exact XPT2046 mapping the legacy menu already verified; TFT_eSPI's
  // own getTouch calibration is a different path and was offset on V2.
  if (readTouchXYDismiss(x, y)) return true;
  uint16_t tx = 0, ty = 0;
  if (tft.getTouch(&tx, &ty, 200)) {
    x = static_cast<int>(tx);
    y = static_cast<int>(ty);
    return true;
  }
  return false;
}

// Legacy loop reads button levels, so wait for release or the OPEN LEGACY press
// would immediately select the first legacy entry.
void waitInputRelease(uint32_t maxMs = 800) {
  const uint32_t start = millis();
  while (millis() - start < maxMs) {
    int x = 0, y = 0;
    if (!touchDownAt(x, y) && !anyPhysicalButtonHeld()) return;
    delay(10);
  }
}

// ── 9-point touch calibration (SYS → Touch Calibrate) ─────────────────────
// Raw samples per target; corners give X/Y extents, center/edges validate
// linearity. Press/release are debounced so one touch is not counted twice.
static bool waitCalRelease(uint32_t maxMs = 3000) {
  const uint32_t t0 = millis();
  while (millis() - t0 < maxMs) {
    int16_t x = 0, y = 0;
    if (!readTouchRawXY(x, y, 150)) {
      // require 120 ms of continuous release
      const uint32_t r0 = millis();
      bool stable = true;
      while (millis() - r0 < 120) {
        if (readTouchRawXY(x, y, 120)) { stable = false; break; }
        delay(10);
      }
      if (stable) return true;
    }
    delay(10);
  }
  return false;
}

static bool sampleCalPoint(int16_t& outX, int16_t& outY) {
  // Wait for a fresh press (after release was confirmed by caller).
  const uint32_t t0 = millis();
  int16_t x = 0, y = 0;
  while (millis() - t0 < 30000) {
    if (readTouchRawXY(x, y, 150)) break;
    delay(10);
  }
  if (millis() - t0 >= 30000) return false;
  delay(60);  // settle
  long sx = 0, sy = 0;
  int n = 0;
  const uint32_t s0 = millis();
  while (millis() - s0 < 400) {
    if (readTouchRawXY(x, y, 120)) {
      sx += x; sy += y; ++n;
    }
    delay(10);
  }
  if (n < 5) return false;
  outX = static_cast<int16_t>(sx / n);
  outY = static_cast<int16_t>(sy / n);
  return true;
}

static uint16_t median3(uint16_t a, uint16_t b, uint16_t c) {
  if (a > b) { uint16_t t = a; a = b; b = t; }
  if (b > c) { uint16_t t = b; b = c; c = t; }
  if (a > b) { uint16_t t = a; a = b; b = t; }
  return b;
}

static bool runCalibration() {
  // 3x3 targets; center/edges improve linearity checks.
  const int16_t px[9] = {24, 120, 216, 24, 120, 216, 24, 120, 216};
  const int16_t py[9] = {32, 32, 32, 160, 160, 160, 288, 288, 288};
  uint16_t rx[9], ry[9];
  waitCalRelease();
  for (int i = 0; i < 9; ++i) {
    tft.fillScreen(DIV_COLOR_INK);
    tft.drawRect(0, 0, kScreenW, kScreenH, DIV_COLOR_LINE);
    tft.fillCircle(px[i], py[i], 8, DIV_COLOR_AMBER);
    tft.drawCircle(px[i], py[i], 14, DIV_COLOR_AMBER_HI);
    char msg[32];
    snprintf(msg, sizeof(msg), "CALIBRATE %d/9", i + 1);
    textAt(8, 8, 2, DIV_COLOR_BONE, DIV_COLOR_INK, TL_DATUM, msg);
    textAt(8, 28, 1, DIV_COLOR_MUTED, DIV_COLOR_INK, TL_DATUM, "hold the target");
    int16_t x = 0, y = 0;
    Serial.printf("[cal] target %d/%d at %d,%d\n", i + 1, 9, px[i], py[i]);
    if (!sampleCalPoint(x, y)) {
      textAt(8, kScreenH / 2, 2, DIV_COLOR_RED, DIV_COLOR_INK, TL_DATUM, "CAL TIMEOUT");
      delay(1200);
      return false;
    }
    rx[i] = static_cast<uint16_t>(x);
    ry[i] = static_cast<uint16_t>(y);
    Serial.printf("[cal] point %d raw=%u,%u\n", i + 1, rx[i], ry[i]);
    waitCalRelease();
  }
  // Left/right/top/bottom groups -> robust medians. On this panel raw Y
  // decreases from top to bottom, so store top/bottom explicitly instead of
  // assuming yMax is the bottom edge (the old 4-point code inverted it).
  const uint16_t xMin = median3(rx[0], rx[3], rx[6]);
  const uint16_t xMax = median3(rx[2], rx[5], rx[8]);
  const uint16_t yTop = median3(ry[0], ry[1], ry[2]);
  const uint16_t yBottom = median3(ry[6], ry[7], ry[8]);
  const int ySpan = (yTop > yBottom) ? (int)yTop - (int)yBottom : (int)yBottom - (int)yTop;
  bool ok = (xMax > xMin + 400) && (ySpan > 400);
  if (ok) {
    auto& st = settings();
    st.touchXMin = xMin;
    st.touchXMax = xMax;
#if defined(BOARD_CYD)
    st.touchYMin = yTop;
    st.touchYMax = yBottom;
#else
    // mapTouchToScreen() uses (touchYMax -> touchYMin); source min must be top.
    st.touchYMax = yTop;
    st.touchYMin = yBottom;
#endif
    ok = settingsSave();
  }
  tft.fillScreen(DIV_COLOR_INK);
  textAt(8, 8, 2, ok ? DIV_COLOR_GREEN : DIV_COLOR_RED, DIV_COLOR_INK, TL_DATUM,
         ok ? "CALIBRATION SAVED" : "CALIBRATION FAILED");
  char buf[64];
  snprintf(buf, sizeof(buf), "X:%u..%u Ytop:%u Ybot:%u", xMin, xMax, yTop, yBottom);
  textAt(8, 34, 1, DIV_COLOR_BONE, DIV_COLOR_INK, TL_DATUM, buf);
  Serial.printf("[shell] cal x=%u..%u ytop=%u ybottom=%u ok=%d\n", xMin, xMax, yTop, yBottom, (int)ok);
  delay(1500);
  s_screen = Screen::Home;
  s_focus = kCatCount;
  s_touchHeld = false;
  s_touchUpAt = 0;
  drawHome();
  return ok;
}

// Direct launch for a few read-only high-frequency tools. They still use the
// legacy feature body, but return to the shell instead of the old submenu.
struct DirectTool {
  const char* id;
  uint8_t submenu;
  void (*setup)();
  void (*loop)();
};

void launchWifiScan() {
  current_submenu_index = 5;
  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = true;
  feature_exit_requested = false;
  WifiScan::wifiscanSetup();
  while (!feature_exit_requested) {
    WifiScan::wifiscanLoop();
    delay(10);
  }
  feature_active = false;
  feature_exit_requested = false;
  in_sub_menu = false;
  is_main_menu = true;
  current_submenu_index = 0;
}

void launchBleScan() {
  current_submenu_index = 7;
  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = true;
  feature_exit_requested = false;
  BleScan::bleScanSetup();
  while (!feature_exit_requested) {
    BleScan::bleScanLoop();
    delay(10);
  }
  feature_active = false;
  feature_exit_requested = false;
  in_sub_menu = false;
  is_main_menu = true;
  current_submenu_index = 0;
}

void launchNrfScan() {
  current_submenu_index = 0;
  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = true;
  feature_exit_requested = false;
  Scanner::scannerSetup();
  while (!feature_exit_requested) {
    Scanner::scannerLoop();
    delay(10);
  }
  feature_active = false;
  feature_exit_requested = false;
  in_sub_menu = false;
  is_main_menu = true;
  current_submenu_index = 0;
}

bool launchDirect(const char* id) {
  waitInputRelease();
  if (strcmp(id, "wifi.scan") == 0) launchWifiScan();
  else if (strcmp(id, "ble.scan") == 0) launchBleScan();
  else if (strcmp(id, "nrf.scanner") == 0) launchNrfScan();
  else return false;
  s_active = true;
  s_screen = Screen::Home;
  s_touchHeld = false;
  s_touchUpAt = 0;
  s_lastAction = millis();
  drawHome();
  return true;
}

void openLegacy() {
  waitInputRelease();
  s_active = false;
  divShellLegacyHandoff();
}

void openTool(int idx) {
  s_tool = idx;
  s_focus = 1;  // default focus on BACK: OPEN LEGACY is deliberately one-way
  s_screen = Screen::Detail;
  drawDetail();
}

void backToHome() {
  s_focus = s_cat;
  s_screen = Screen::Home;
  drawHome();
}

void backToCategory() {
  s_focus = rowOfTool(s_tool);
  s_screen = Screen::Category;
  drawCategory();
}

void categoryPageDelta(int d) {
  const int pages = catPageCount(s_cat);
  if (s_page + d < 0 || s_page + d >= pages) return;
  s_page += d;
  s_focus = 0;
  drawCategory();
}

void catFocusStep(int d) {
  const int old = s_focus;
  const int nf = constrain(s_focus + d, 0, rowsOnPage());
  if (nf == old) return;
  s_focus = nf;
  if (old < rowsOnPage()) drawCategoryRow(old, false);
  if (nf < rowsOnPage()) drawCategoryRow(nf, true);
  if (old >= rowsOnPage() || nf >= rowsOnPage()) drawCategoryFooter();
}

void homeFocusStep(int dc, int dr) {
  const int old = s_focus;
  const int nf = constrain(s_focus / 3 + dr, 0, 2) * 3 + constrain(s_focus % 3 + dc, 0, 2);
  if (nf == old) return;
  s_focus = nf;
  drawHomeTile(old, false);
  drawHomeTile(nf, true);
}

void detailFocus(int f) {
  if (s_focus == f) return;
  s_focus = f;
  footerButton(detailFooter(0), "OPEN LEGACY", true, s_focus == 0);
  footerButton(detailFooter(1), "BACK", true, s_focus == 1);
}

void activateFocused() {
  if (s_screen == Screen::Home) {
    if (s_focus == kCatCount) return openLegacy();
    s_cat = s_focus;
    s_page = 0;
    s_focus = 0;
    s_screen = Screen::Category;
    drawCategory();
  } else if (s_screen == Screen::Category) {
    if (s_focus >= rowsOnPage()) return backToHome();
    const int idx = toolIndexAt(s_cat, s_page, s_focus);
    if (idx >= 0) openTool(idx);
  } else {
    if (s_focus == 0) {
      if (s_tool >= 0) {
        if (strcmp(DIV_TOOLS[s_tool].id, "tools.touch_calib") == 0) {
          runCalibration();
          return;
        }
        if (launchDirect(DIV_TOOLS[s_tool].id)) return;
      }
      return openLegacy();
    }
    backToCategory();
  }
}

void handleTouch(int16_t x, int16_t y) {
  if (s_screen == Screen::Home) {
    for (int i = 0; i < kHomeTiles; ++i) {
      if (!homeTile(i).hit(x, y)) continue;
      s_focus = i;
      activateFocused();
      return;
    }
  } else if (s_screen == Screen::Category) {
    for (int r = 0; r < kRowsPerPage; ++r) {
      const int idx = toolIndexAt(s_cat, s_page, r);
      if (idx >= 0 && catRow(r).hit(x, y)) return openTool(idx);
    }
    if (catFooter(0).hit(x, y)) return categoryPageDelta(-1);
    if (catFooter(1).hit(x, y)) return categoryPageDelta(1);
    if (catFooter(2).hit(x, y)) return backToHome();
  } else {
    if (detailFooter(0).hit(x, y)) {
      if (s_tool >= 0) {
        if (strcmp(DIV_TOOLS[s_tool].id, "tools.touch_calib") == 0) {
          runCalibration();
          return;
        }
        if (launchDirect(DIV_TOOLS[s_tool].id)) return;
      }
      return openLegacy();
    }
    if (detailFooter(1).hit(x, y)) return backToCategory();
  }
}

}  // namespace

// ── public API ──────────────────────────────────────────────────────────────

bool shellActive() { return s_active; }

void shellSetup() {
  // TFT_eSPI calibration: raw range from settings(), portrait 240x320, Y
  // inverted to match Touchscreen.cpp mapTouchToScreen() on the V2 panel.
  uint16_t cal[5] = {
      settings().touchXMin,
      static_cast<uint16_t>(settings().touchXMax - settings().touchXMin),
      settings().touchYMin,
      static_cast<uint16_t>(settings().touchYMax - settings().touchYMin),
      0x04,  // rotate=0, invert_x=0, invert_y=1
  };
  tft.setTouch(cal);
  s_screen = Screen::Home;
  s_cat = 0;
  s_page = 0;
  s_focus = 0;
  s_tool = -1;
  s_touchHeld = false;
  s_lastAction = millis();
  s_active = true;
  drawHome();
}

void shellLoop() {
  if (!s_active) return;
  const uint32_t now = millis();

  int tx = 0, ty = 0;
  const bool down = touchDownAt(tx, ty);
  if (down) {
    s_touchUpAt = 0;
    if (!s_touchHeld) {
      s_touchHeld = true;  // one action per physical press
      if (now - s_lastAction >= kTouchLockMs) {
        s_lastAction = now;
        handleTouch(static_cast<int16_t>(tx), static_cast<int16_t>(ty));
      }
    }
  } else if (s_touchHeld) {
    // Touch controllers bounce for tens of ms; require a long stable release
    // before accepting another press. This is the single->double click fix.
    if (s_touchUpAt == 0) s_touchUpAt = now;
    if (now - s_touchUpAt >= kReleaseStableMs) {
      s_touchHeld = false;
      s_touchUpAt = 0;
    }
  } else {
    s_touchUpAt = 0;
  }
  if (!s_active) return;  // OPEN LEGACY already handed off

  // Read every edge each pass so a quick tap is not lost to the debounce gate.
  const bool up = isButtonPressedEdge(BTN_UP);
  const bool dn = isButtonPressedEdge(BTN_DOWN);
  const bool lf = isButtonPressedEdge(BTN_LEFT);
  const bool rt = isButtonPressedEdge(BTN_RIGHT);
  const bool ok = isButtonPressedEdge(BTN_SELECT);
  if (now - s_lastAction < kBtnDebounceMs || !(up || dn || lf || rt || ok)) return;
  s_lastAction = now;

  if (s_screen == Screen::Home) {
    if (up) return homeFocusStep(0, -1);
    if (dn) return homeFocusStep(0, 1);
    if (lf) return homeFocusStep(-1, 0);
    if (rt) return homeFocusStep(1, 0);
    activateFocused();
  } else if (s_screen == Screen::Category) {
    if (up) return catFocusStep(-1);
    if (dn) return catFocusStep(1);
    if (lf) return categoryPageDelta(-1);
    if (rt) return categoryPageDelta(1);
    activateFocused();
  } else {
    if (up || lf) return detailFocus(0);
    if (dn || rt) return detailFocus(1);
    activateFocused();
  }
}
