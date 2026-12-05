// RF-Lab · ESP32-DIV V2.0 R1 探针
// 仅用于 R1 体检:通过 CP2102/UART0 115200 逐项量硬件,不做 UI/桥接。
// 不依赖上游 src/;引脚与 docs/05 §1.4/§1.5 的 V2 定义一致。
#include <Arduino.h>
#include <esp_system.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <TFT_eSPI.h>
#include <RF24.h>
#include <IRremoteESP8266.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>
#include <NimBLEDevice.h>

// ── V2.0 pins(与上游 shared.h 一致)────────────────────────────────
static const int PIN_TFT_BL   = 7;
static const int PIN_SD_CS    = 10;
static const int PIN_SD_CD    = 38;
static const int PIN_CC_SCK   = 12;
static const int PIN_CC_MISO  = 13;
static const int PIN_CC_MOSI  = 11;
static const int PIN_CC_CS    = 5;
static const int PIN_CC_GDO0  = 6;
static const int PIN_IR_RX    = 21;
static const int PIN_IR_TX    = 14;
static const int PIN_LED      = 1;
static const int PIN_BATT     = 2;
static const int PIN_TOUCH_CS = 18;

static TFT_eSPI tft;
static bool s_tftReady = false;

// PCF8574 V2 key bits(shared.h):UP=7 DOWN=5 LEFT=3 RIGHT=4 SELECT=6
static const char* pcfBitName(int b) {
  switch (b) {
    case 3: return "LEFT";
    case 4: return "RIGHT";
    case 5: return "DOWN";
    case 6: return "SELECT";
    case 7: return "UP";
    default: return "-";
  }
}

static void showMsg(const char* msg) {
  Serial.printf("[tft] %s\n", msg);
  if (!s_tftReady) return;
  tft.fillRect(0, 0, 320, 36, TFT_BLACK);
  tft.setCursor(4, 4);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.print(msg);
}

static void tftInit() {
  if (s_tftReady) return;
  pinMode(PIN_TFT_BL, OUTPUT);
  digitalWrite(PIN_TFT_BL, HIGH);
  tft.init();
  tft.setRotation(2);
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  s_tftReady = true;
  Serial.println("[tft] init ok");
}

static void printHelp() {
  Serial.println("commands:");
  Serial.println("  id                 chip/flash/psram/mac/heap");
  Serial.println("  i2c                scan candidate pin pairs 0x08..0x77");
  Serial.println("  pcf [sec]          PCF8574 monitor (default 60s)");
  Serial.println("  pcftest            PCF8574 write 00/FF readback self-test");
  Serial.println("  touch              guided raw touch capture (TL/TR/BR/BL/C)");
  Serial.println("  touchcal           TFT_eSPI arrow calibration + mapped test");
  Serial.println("  touchmap           mapped x/y test using calibrated values");
  Serial.println("  sd | sdhot         SD mount/list/rw | card-detect monitor");
  Serial.println("  cc1101             PARTNUM/VERSION/FREQ/RSSI");
  Serial.println("  cc1101rx [sec]     OOK raw RX on GDO0(GPIO6), capture edges");
  Serial.println("  cc1101replay       replay last captured edges via OOK TX");
  Serial.println("  cc1101rxreplay [s] capture then immediately replay (C3 mutual test)");
  Serial.println("  nrf 1|2|3          RF24 CONFIG/STATUS (all CSN deselected first)");
  Serial.println("  nrfpair <tx> <rx> [n]  directed 2.4G link (e.g. 1 2 100)");
  Serial.println("                     no arg: #2<->#3 both ways; 'n' / 'n pa': old style");
  Serial.println("  nrfdiag [1|2|3]    raw SPI regs @1/4/8MHz + MISO/CSN levels");
  Serial.println("  batt               ADC mV/raw on GPIO2 (not battery divider on V2)");
  Serial.println("  ip5306             read IP5306 0x75 regs 0x70..0x7F");
  Serial.println("  irrx [sec]         IR receive/decode (GPIO21)");
  Serial.println("  irtx               IR NEC test TX (GPIO14)");
  Serial.println("  led r g b          WS2812 (GPIO1)");
  Serial.println("  beep [ms]          buzzer (GPIO2, shares with ADC)");
  Serial.println("  wifi [ssid pass]   start AP (default DIV-R1/r1test1234)");
  Serial.println("  ble                BLE adv/GATT + MTU + 5-wrong-PIN test");
  Serial.println("  heap               free heap / psram");
}

static void cmdId() {
  Serial.printf("chip=%s rev=%d cores=%d\n", ESP.getChipModel(), ESP.getChipRevision(),
                ESP.getChipCores());
  Serial.printf("flash=%u bytes  psram=%u bytes  psramFound=%d\n",
                (unsigned)ESP.getFlashChipSize(), (unsigned)ESP.getPsramSize(),
                (int)psramFound());
  Serial.printf("sdk=%s\n", ESP.getSdkVersion());
  Serial.printf("mac=%s\n", WiFi.macAddress().c_str());
  Serial.printf("boot_ms=%lu  free_heap=%u  min_free=%u\n", (unsigned long)millis(),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
}

static bool i2cProbePair(uint8_t sda, uint8_t scl, bool* pcf, bool* eep) {
  Wire.begin(sda, scl);
  Wire.setClock(100000);
  delay(20);
  for (uint8_t a = 0x08; a <= 0x77; ++a) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  I2C  sda=%u scl=%u addr=0x%02X\n", sda, scl, a);
      if (a >= 0x20 && a <= 0x27) *pcf = true;
      if (a == 0x55) *eep = true;
    }
  }
  Wire.end();
  pinMode(sda, INPUT_PULLUP);
  pinMode(scl, INPUT_PULLUP);
  return true;
}

static void cmdI2c() {
  static const uint8_t pairs[][2] = {
      {8, 9}, {0, 1}, {5, 6}, {4, 5}, {1, 2}, {2, 3}, {15, 16}, {47, 48}};
  bool pcf = false, eep = false;
  Serial.println("I2C scan (skip 19/20 USB, 43/44 UART0):");
  for (auto& p : pairs) i2cProbePair(p[0], p[1], &pcf, &eep);
  Serial.printf("I2C summary: pcf(0x20-0x27)=%d 0x55=%d\n", (int)pcf, (int)eep);
}

static bool pcfFind(uint8_t* sda, uint8_t* scl, uint8_t* addr) {
  static const uint8_t pairs[][2] = {
      {8, 9}, {0, 1}, {5, 6}, {4, 5}, {1, 2}, {2, 3}, {15, 16}, {47, 48}};
  for (auto& p : pairs) {
    Wire.begin(p[0], p[1]);
    Wire.setClock(100000);
    delay(20);
    for (uint8_t a = 0x20; a <= 0x27; ++a) {
      Wire.beginTransmission(a);
      if (Wire.endTransmission() == 0) {
        *sda = p[0];
        *scl = p[1];
        *addr = a;
        Wire.end();
        return true;
      }
    }
    Wire.end();
  }
  return false;
}

static void cmdPcfTest() {
  Wire.begin(8, 9);
  Wire.setClock(100000);
  auto wr = [](uint8_t v) {
    Wire.beginTransmission(0x20); Wire.write(v); return Wire.endTransmission();
  };
  auto rd = []() -> int {
    Wire.requestFrom((uint8_t)0x20, (uint8_t)1);
    return Wire.available() ? Wire.read() : -1;
  };
  int e1 = wr(0x00); delay(5); int r0 = rd();
  int e2 = wr(0xFF); delay(5); int r1 = rd();
  Serial.printf("PCF self-test: write00=%d read=0x%02X  writeFF=%d read=0x%02X\n", e1, r0, e2, r1);
  Wire.end();
}

static void cmdPcf(uint32_t sec) {
  uint8_t sda = 0, scl = 0, addr = 0;
  if (!pcfFind(&sda, &scl, &addr)) {
    Serial.println("PCF: not found on 0x20-0x27 (touch-only?)");
    return;
  }
  Serial.printf("PCF: sda=%u scl=%u addr=0x%02X\n", sda, scl, addr);
  Wire.begin(sda, scl);
  Wire.setClock(100000);
  Wire.beginTransmission(addr);
  Wire.write(0xFF);
  Wire.endTransmission();
  uint8_t prev = 0xFF;
  int presses[8] = {0};
  unsigned long t0 = millis();
  unsigned long lastRaw = 0;
  while (millis() - t0 < sec * 1000UL) {
    Wire.requestFrom(addr, (uint8_t)1);
    if (!Wire.available()) { delay(5); continue; }
    uint8_t b = Wire.read();
    if (millis() - lastRaw > 500) {
      Serial.printf("PCF raw=0x%02X t=%lu\n", b, (unsigned long)(millis() - t0));
      lastRaw = millis();
    }
    if (b != prev) {
      Serial.printf("PCF t=%lu raw=0x%02X", (unsigned long)(millis() - t0), b);
      for (int i = 0; i < 8; ++i) {
        bool now = (b >> i) & 1;
        bool was = (prev >> i) & 1;
        if (was && !now) {
          presses[i]++;
          Serial.printf(" [%d:%s PRESS]", i, pcfBitName(i));
        } else if (!was && now) {
          Serial.printf(" [%d:%s release]", i, pcfBitName(i));
        }
      }
      Serial.println();
      prev = b;
    }
    delay(10);
  }
  Serial.println("PCF counts (falling edge):");
  for (int i = 0; i < 8; ++i)
    if (presses[i]) Serial.printf("  bit%d %-6s = %d\n", i, pcfBitName(i), presses[i]);
  Wire.end();
}

static void cmdTouch() {
  tftInit();
  const char* names[5] = {"TOP-LEFT", "TOP-RIGHT", "BOTTOM-RIGHT", "BOTTOM-LEFT", "CENTER"};
  uint16_t allMinX = 4095, allMaxX = 0, allMinY = 4095, allMaxY = 0;
  for (int ph = 0; ph < 5; ++ph) {
    char msg[48];
    snprintf(msg, sizeof(msg), "TOUCH %s", names[ph]);
    showMsg(msg);
    Serial.printf("TOUCH: touch %s (waiting for z>300)\n", names[ph]);
    unsigned long wait0 = millis();
    while (millis() - wait0 < 30000) {
      if (tft.getTouchRawZ() > 300) break;
      delay(10);
    }
    uint16_t mnx = 4095, mxx = 0, mny = 4095, mxy = 0;
    int n = 0;
    unsigned long t0 = millis();
    while (millis() - t0 < 1500) {
      uint16_t z = tft.getTouchRawZ();
      if (z > 250) {
        uint16_t x = 0, y = 0;
        tft.getTouchRaw(&x, &y);
        mnx = min(mnx, x); mxx = max(mxx, x);
        mny = min(mny, y); mxy = max(mxy, y);
        n++;
      }
      delay(10);
    }
    if (n == 0) {
      Serial.printf("TOUCH %s: no samples (timeout)\n", names[ph]);
      continue;
    }
    allMinX = min(allMinX, mnx); allMaxX = max(allMaxX, mxx);
    allMinY = min(allMinY, mny); allMaxY = max(allMaxY, mxy);
    Serial.printf("TOUCH %s: n=%d raw_x=%u..%u raw_y=%u..%u\n", names[ph], n, mnx, mxx, mny, mxy);
    unsigned long rel0 = millis();
    while (millis() - rel0 < 3000 && tft.getTouchRawZ() > 150) delay(10);
  }
  Serial.printf("TOUCH summary: raw_x=%u..%u raw_y=%u..%u (span %u/%u)\n", allMinX, allMaxX,
                allMinY, allMaxY, allMaxX - allMinX, allMaxY - allMinY);
  showMsg("TOUCH done");
}

static void cmdTouchCal() {
  tftInit();
  tft.fillScreen(TFT_BLACK);
  tft.setCursor(10, 10);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.println("Touch the arrows");
  tft.setTextSize(1);
  tft.println("hold until the next arrow appears");
  Serial.println("TOUCHCAL: follow the on-screen arrows (4 points)");
  uint16_t cal[5] = {0};
  tft.calibrateTouch(cal, TFT_MAGENTA, TFT_BLACK, 15);
  Serial.printf("TOUCHCAL: data=%u,%u,%u,%u,%u\n", cal[0], cal[1], cal[2], cal[3], cal[4]);
  tft.setTouch(cal);
  tft.fillScreen(TFT_BLACK);
  tft.setCursor(10, 10);
  tft.setTextSize(2);
  tft.println("Calibration OK");
  tft.setTextSize(1);
  tft.println("touch points for mapped output (10s)");
  Serial.println("TOUCHCAL: mapped output 10s; touch TL/TR/BR/BL/C");
  unsigned long t0 = millis();
  unsigned long last = 0;
  while (millis() - t0 < 10000) {
    uint16_t x = 0, y = 0;
    if (tft.getTouch(&x, &y, 600) && millis() - last > 150) {
      Serial.printf("TOUCHCAL map t=%lu x=%u y=%u\n", (unsigned long)(millis() - t0), x, y);
      last = millis();
    }
    delay(20);
  }
  Serial.println("TOUCHCAL done");
}

static void cmdTouchMap() {
  tftInit();
  uint16_t cal[5] = {276, 3523, 217, 3467, 6};
  tft.setTouch(cal);
  tft.fillScreen(TFT_BLACK);
  tft.setCursor(10, 10);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.println("TOUCHMAP");
  tft.setTextSize(1);
  tft.println("touch TL TR BR BL C (25s)");
  Serial.println("TOUCHMAP: touch TL/TR/BR/BL/C (25s), mapped 0..319 x 0..239");
  unsigned long t0 = millis();
  unsigned long last = 0;
  while (millis() - t0 < 25000) {
    uint16_t x = 0, y = 0;
    if (tft.getTouch(&x, &y, 300) && millis() - last > 120) {
      Serial.printf("TOUCHMAP t=%lu x=%u y=%u\n", (unsigned long)(millis() - t0), x, y);
      last = millis();
    }
    delay(20);
  }
  Serial.println("TOUCHMAP done");
}

static void cmdSd() {
  pinMode(PIN_SD_CD, INPUT_PULLUP);
  Serial.printf("SD CD(GPIO38)=%d\n", digitalRead(PIN_SD_CD));
  // Deselect every other device on the shared SPI bus before mounting SD.
  pinMode(PIN_CC_CS, OUTPUT);   digitalWrite(PIN_CC_CS, HIGH);
  pinMode(PIN_TOUCH_CS, OUTPUT); digitalWrite(PIN_TOUCH_CS, HIGH);
  pinMode(PIN_SD_CS, OUTPUT);
  digitalWrite(PIN_SD_CS, HIGH);
  SPI.begin(PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI, PIN_SD_CS);
  bool ok = false;
  const uint32_t speeds[] = {1000000, 4000000, 10000000, 20000000};
  for (uint32_t hz : speeds) {
    ok = SD.begin(PIN_SD_CS, SPI, hz);
    Serial.printf("SD.begin @%lu Hz=%d cardType=%d cardSize=%llu sectorCount=%lu\n",
                  (unsigned long)hz, (int)ok, (int)SD.cardType(),
                  (unsigned long long)SD.cardSize(), (unsigned long)SD.numSectors());
    if (ok) break;
    SD.end();
    delay(50);
  }
  if (!ok) { SPI.end(); return; }
  File root = SD.open("/");
  int listed = 0;
  if (root) {
    for (File f = root.openNextFile(); f && listed < 20; f = root.openNextFile()) {
      Serial.printf("  %s %s %u\n", f.isDirectory() ? "DIR " : "FILE", f.name(),
                    (unsigned)f.size());
      listed++;
    }
    root.close();
  }
  File sj = SD.open("/settings.json");
  if (sj) {
    Serial.println("settings.json:");
    char buf[257];
    size_t n;
    int total = 0;
    while ((n = sj.readBytes(buf, sizeof(buf) - 1)) > 0 && total < 2048) {
      buf[n] = 0;
      Serial.write((const uint8_t*)buf, n);
      total += n;
    }
    Serial.println();
    sj.close();
  }
  File w = SD.open("/r1test.txt", FILE_WRITE);
  if (w) {
    w.printf("r1 %lu\n", (unsigned long)millis());
    w.close();
    File r = SD.open("/r1test.txt");
    if (r) {
      Serial.print("SD write/read: ");
      while (r.available()) Serial.write(r.read());
      r.close();
    }
  } else {
    Serial.println("SD write failed");
  }
  SD.end();
  SPI.end();
}

static void cmdSdHot() {
  pinMode(PIN_SD_CD, INPUT_PULLUP);
  int prev = digitalRead(PIN_SD_CD);
  Serial.printf("SD hotplug monitor 30s: CD=%d (remove/insert card)\n", prev);
  unsigned long t0 = millis();
  while (millis() - t0 < 30000) {
    int v = digitalRead(PIN_SD_CD);
    if (v != prev) {
      Serial.printf("SD CD %d -> %d at t=%lu\n", prev, v, (unsigned long)(millis() - t0));
      prev = v;
    }
    delay(20);
  }
  Serial.println("SD hotplug monitor done");
}

static bool s_ccMisoTimeout = false;

static bool cc1101WaitMiso(uint32_t ms) {
  uint32_t t = millis();
  while (digitalRead(PIN_CC_MISO)) {
    if (millis() - t > ms) { s_ccMisoTimeout = true; return false; }
  }
  return true;
}

static bool cc1101Strobe(uint8_t cmd) {
  s_ccMisoTimeout = false;
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_CC_CS, LOW);
  bool ok = cc1101WaitMiso(20);
  if (ok) SPI.transfer(cmd);
  digitalWrite(PIN_CC_CS, HIGH);
  SPI.endTransaction();
  return ok;
}

static bool cc1101Write(uint8_t addr, uint8_t val) {
  s_ccMisoTimeout = false;
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_CC_CS, LOW);
  bool ok = cc1101WaitMiso(20);
  if (ok) { SPI.transfer(addr & 0x3F); SPI.transfer(val); }
  digitalWrite(PIN_CC_CS, HIGH);
  SPI.endTransaction();
  return ok;
}

static bool cc1101ReadRaw(uint8_t addr, uint8_t* out) {
  s_ccMisoTimeout = false;
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_CC_CS, LOW);
  bool ok = cc1101WaitMiso(20);
  if (ok) { SPI.transfer(addr); *out = SPI.transfer(0); }
  digitalWrite(PIN_CC_CS, HIGH);
  SPI.endTransaction();
  return ok;
}

static bool cc1101ReadStatus(uint8_t addr, uint8_t* out) { return cc1101ReadRaw(addr | 0xC0, out); }
static bool cc1101ReadReg(uint8_t addr, uint8_t* out) { return cc1101ReadRaw(addr | 0x80, out); }

static void cmdCc1101() {
  // 不用 SmartRC 的 SpiReadStatus:它用 while(digitalRead(MISO)) 死等,
  // 无 CC1101/MISO 不拉低时会把固件挂死。这里全部带 20ms 超时。
  SPI.begin(PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI, PIN_CC_CS);
  pinMode(PIN_CC_CS, OUTPUT);
  digitalWrite(PIN_CC_CS, HIGH);
  delay(20);
  bool ok = cc1101Strobe(0x30);  // SRES
  delay(30);
  uint8_t part = 0xFF, ver = 0xFF, marc = 0xFF, rssi = 0xFF;
  bool r1 = cc1101ReadStatus(0x30, &part);
  bool r2 = cc1101ReadStatus(0x31, &ver);
  cc1101ReadStatus(0x35, &marc);
  Serial.printf("CC1101 strobe=%d part=0x%02X ver=0x%02X marc=0x%02X miso_timeout=%d\n",
                (int)ok, part, ver, marc, (int)s_ccMisoTimeout);
  if (!r1 || !r2) {
    Serial.println("CC1101: no response (MISO not driven / no module / wrong pins)");
    SPI.end();
    return;
  }
  uint32_t f = (uint32_t)(433.92 * 65536.0 / 26.0) & 0xFFFFFF;
  cc1101Write(0x0D, (f >> 16) & 0xFF);
  cc1101Write(0x0E, (f >> 8) & 0xFF);
  cc1101Write(0x0F, f & 0xFF);
  uint8_t f2 = 0, f1 = 0, f0 = 0;
  cc1101ReadReg(0x0D, &f2);
  cc1101ReadReg(0x0E, &f1);
  cc1101ReadReg(0x0F, &f0);
  double mhz = (((uint32_t)f2 << 16) | ((uint32_t)f1 << 8) | f0) * 26.0 / 65536.0;
  Serial.printf("CC1101 FREQ regs=%02X %02X %02X -> %.3f MHz\n", f2, f1, f0, mhz);
  cc1101Strobe(0x34);  // SRX
  delay(30);
  cc1101ReadStatus(0x35, &marc);
  cc1101ReadStatus(0x34, &rssi);
  int8_t r = (int8_t)rssi;
  double dbm = r / 2.0 - 74.0;
  Serial.printf("CC1101 RX marc=0x%02X rssi_raw=%d -> %.1f dBm\n", marc, (int)r, dbm);
  cc1101Strobe(0x36);  // SIDLE
  SPI.end();
}

// ── CC1101 OOK raw RX/TX (for C3 mutual test) ─────────────────────────
static uint32_t s_edgeUs[4096];
static uint8_t s_edgeLevel[4096];
static int s_edgeCount = 0;

static bool cc1101WriteBurst(uint8_t addr, const uint8_t* data, int n) {
  s_ccMisoTimeout = false;
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_CC_CS, LOW);
  bool ok = cc1101WaitMiso(20);
  if (ok) {
    SPI.transfer(addr | 0x40);
    for (int i = 0; i < n; ++i) SPI.transfer(data[i]);
  }
  digitalWrite(PIN_CC_CS, HIGH);
  SPI.endTransaction();
  return ok;
}

static void cc1101OokConfig(bool tx) {
  SPI.begin(PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI, PIN_CC_CS);
  pinMode(PIN_CC_CS, OUTPUT);
  digitalWrite(PIN_CC_CS, HIGH);
  delay(10);
  cc1101Strobe(0x30);  // SRES
  delay(20);

  static const uint8_t regs[][2] = {
      {0x0B, 0x06}, {0x13, 0x02}, {0x14, 0xF8}, {0x0A, 0x00},
      {0x15, 0x47}, {0x21, 0x56}, {0x18, 0x18}, {0x19, 0x16},
      {0x1A, 0x1C}, {0x1B, 0xC7}, {0x1C, 0x00}, {0x1D, 0xB2},
      {0x23, 0xE9}, {0x24, 0x2A}, {0x25, 0x00}, {0x26, 0x1F},
      {0x29, 0x59}, {0x2C, 0x81}, {0x2D, 0x35}, {0x2E, 0x09},
      {0x07, 0x04}, {0x09, 0x00}, {0x06, 0x00},
  };
  for (auto& r : regs) cc1101Write(r[0], r[1]);
  uint32_t f = (uint32_t)(433.92 * 65536.0 / 26.0) & 0xFFFFFF;
  cc1101Write(0x0D, (f >> 16) & 0xFF);
  cc1101Write(0x0E, (f >> 8) & 0xFF);
  cc1101Write(0x0F, f & 0xFF);
  cc1101Write(0x12, 0x30);  // ASK/OOK, no sync
  cc1101Write(0x08, 0x32);  // async serial, infinite
  cc1101Write(0x22, 0x11);  // FREND0: ASK PA
  uint8_t pa[8] = {0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  cc1101WriteBurst(0x3E, pa, 8);
  cc1101Write(0x02, tx ? 0x0E : 0x0D);  // IOCFG0: async in/out
  cc1101Strobe(0x33);  // SCAL
  delay(2);
}

static void waitUs(uint32_t us) {
  if (us >= 2000) delay(us / 1000);
  else delayMicroseconds(us);
}

static void cmdCc1101Replay();

static void cmdCc1101Rx(uint32_t sec, bool replayAfter) {
  cc1101OokConfig(false);
  pinMode(PIN_CC_GDO0, INPUT);
  cc1101Strobe(0x34);  // SRX
  delay(5);
  Serial.printf("CC1101 RX OOK %lus, GDO0=GPIO%d\n", (unsigned long)sec, PIN_CC_GDO0);
  s_edgeCount = 0;
  int last = digitalRead(PIN_CC_GDO0);
  uint32_t t0 = micros();
  unsigned long start = millis();
  while (millis() - start < sec * 1000UL) {
    int v = digitalRead(PIN_CC_GDO0);
    if (v != last) {
      uint32_t d = micros() - t0;
      if (d > 0 && s_edgeCount < 4096) {
        s_edgeLevel[s_edgeCount] = (uint8_t)last;
        s_edgeUs[s_edgeCount] = d;
        ++s_edgeCount;
      }
      last = v;
      t0 = micros();
    }
  }
  cc1101Strobe(0x36);  // SIDLE
  Serial.printf("CC1101 RX edges=%d\n", s_edgeCount);
  for (int i = 0; i < s_edgeCount && i < 48; ++i) {
    Serial.printf("  %s %lu us\n", s_edgeLevel[i] ? "HIGH" : "LOW ",
                  (unsigned long)s_edgeUs[i]);
  }
  uint32_t mn = 0xFFFFFFFF, mx = 0;
  for (int i = 0; i < s_edgeCount; ++i) {
    mn = min(mn, s_edgeUs[i]);
    mx = max(mx, s_edgeUs[i]);
  }
  if (s_edgeCount) Serial.printf("  range %lu..%lu us\n", (unsigned long)mn, (unsigned long)mx);
  if (replayAfter) {
    Serial.println("CC1101 RX done; replaying captured edges now...");
    cmdCc1101Replay();
  }
}

static void cmdCc1101Replay() {
  if (s_edgeCount == 0) {
    Serial.println("CC1101 replay: no captured edges (run cc1101rx first)");
    return;
  }
  cc1101OokConfig(true);
  pinMode(PIN_CC_GDO0, OUTPUT);
  digitalWrite(PIN_CC_GDO0, LOW);
  delay(2);
  cc1101Strobe(0x35);  // STX
  delay(2);
  for (int i = 0; i < s_edgeCount; ++i) {
    digitalWrite(PIN_CC_GDO0, s_edgeLevel[i]);
    waitUs(s_edgeUs[i]);
  }
  digitalWrite(PIN_CC_GDO0, LOW);
  delay(10);
  cc1101Strobe(0x36);  // SIDLE
  Serial.printf("CC1101 replay: %d edges sent\n", s_edgeCount);
}

// V2 NRF 三路 CE/CSN(与 shared.h 一致)。所有 NRF 命令先走 nrfAllDeselect():
// 冷启动时三路 CSN 都是悬空输入,若某一路漂低就会选中别的模块、由它驱动共享 MISO,
// 让被选中那一路读到坏数据(#1 曾因此在 16/4MHz 全 FAIL,跑过 nrfdiag 后才正常)。
static const int NRF_CE_PINS[3] = {15, 47, 14};
static const int NRF_CSN_PINS[3] = {4, 48, 21};

static void nrfAllDeselect() {
  for (int i = 0; i < 3; ++i) {
    pinMode(NRF_CE_PINS[i], OUTPUT);
    digitalWrite(NRF_CE_PINS[i], LOW);
    pinMode(NRF_CSN_PINS[i], OUTPUT);
    digitalWrite(NRF_CSN_PINS[i], HIGH);
  }
}

static void cmdNrf(int n) {
  if (n < 1 || n > 3) { Serial.println("nrf 1|2|3"); return; }
  const uint8_t ce = (uint8_t)NRF_CE_PINS[n - 1];
  const uint8_t csn = (uint8_t)NRF_CSN_PINS[n - 1];
  nrfAllDeselect();  // 关键:先 CE=L / CSN=H,再初始化目标模块
  SPI.begin(PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI, csn);
  RF24 radio(ce, csn, 16000000);
  bool ok = radio.begin();
  bool conn = ok ? radio.isChipConnected() : false;
  if (!conn) {
    RF24 low(ce, csn, 4000000);
    bool ok2 = low.begin();
    bool conn2 = ok2 ? low.isChipConnected() : false;
    Serial.printf("NRF%d retry@4MHz begin=%d connected=%d\n", n, (int)ok2, (int)conn2);
    if (ok2 && conn2) low.printPrettyDetails();
  }
  Serial.printf("NRF%d ce=%u csn=%u begin=%d connected=%d channel=%u rate=%d\n", n, ce, csn,
                (int)ok, (int)conn, radio.getChannel(), (int)radio.getDataRate());
  if (ok) radio.printPrettyDetails();
  SPI.end();
  nrfAllDeselect();
}

// 无参/单数字的旧式 #2<->#3 双向互测(默认 50 包,PA_MIN)。
// 注意 #3 与 IR TX14/RX21 共用;IR 不要同时用。
static void cmdNrfPairDefault(uint32_t count, uint8_t pa = RF24_PA_MIN) {
  nrfAllDeselect();
  SPI.begin(PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI, NRF_CSN_PINS[1]);
  RF24 a(NRF_CE_PINS[1], NRF_CSN_PINS[1], 16000000);
  RF24 b(NRF_CE_PINS[2], NRF_CSN_PINS[2], 16000000);
  bool oka = a.begin();
  bool okb = b.begin();
  Serial.printf("NRF pair begin: #2=%d #3=%d\n", (int)oka, (int)okb);
  if (!oka || !okb) { SPI.end(); nrfAllDeselect(); return; }
  a.setChannel(76); b.setChannel(76);
  a.setDataRate(RF24_1MBPS); b.setDataRate(RF24_1MBPS);
  a.setPALevel(pa); b.setPALevel(pa);
  a.setAutoAck(true); b.setAutoAck(true);
  uint8_t addr[6] = {0xE7, 0xE7, 0xE7, 0xE7, 0xE7};

  // A(#2) -> B(#3)
  a.openWritingPipe(addr); a.stopListening();
  b.openReadingPipe(1, addr); b.startListening();
  int sent = 0, recv = 0;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t pkt = 0xA0000000u | i;
    if (a.write(&pkt, sizeof(pkt))) ++sent;
    delay(2);
    while (b.available()) {
      uint32_t v = 0;
      b.read(&v, sizeof(v));
      if (++recv <= 3) Serial.printf("  #2->#3 pkt %08lX rpd=%d\n", (unsigned long)v, (int)b.testRPD());
    }
  }
  Serial.printf("NRF #2->#3: sent=%d recv=%d\n", sent, recv);

  // B(#3) -> A(#2)
  b.stopListening(); b.openWritingPipe(addr);
  a.stopListening(); a.openReadingPipe(1, addr); a.startListening();
  sent = recv = 0;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t pkt = 0xB0000000u | i;
    if (b.write(&pkt, sizeof(pkt))) ++sent;
    delay(2);
    while (a.available()) {
      uint32_t v = 0;
      a.read(&v, sizeof(v));
      if (++recv <= 3) Serial.printf("  #3->#2 pkt %08lX rpd=%d\n", (unsigned long)v, (int)a.testRPD());
    }
  }
  Serial.printf("NRF #3->#2: sent=%d recv=%d\n", sent, recv);
  a.stopListening(); b.stopListening();
  SPI.end();
  nrfAllDeselect();
}

// 定向链路:#tx -> #rx 单方向 count 包。begin 失败时调用方再降 4MHz 重试一次。
static bool nrfPairOnce(int tx, int rx, uint32_t count, uint32_t hz) {
  RF24 a(NRF_CE_PINS[tx - 1], NRF_CSN_PINS[tx - 1], hz);
  RF24 b(NRF_CE_PINS[rx - 1], NRF_CSN_PINS[rx - 1], hz);
  bool oka = a.begin();
  bool okb = b.begin();
  Serial.printf("NRF pair begin @%luMHz: #%d=%d #%d=%d\n", (unsigned long)(hz / 1000000UL), tx,
                (int)oka, rx, (int)okb);
  if (!oka || !okb) return false;
  a.setChannel(76); b.setChannel(76);
  a.setDataRate(RF24_1MBPS); b.setDataRate(RF24_1MBPS);
  a.setPALevel(RF24_PA_MIN); b.setPALevel(RF24_PA_MIN);
  a.setAutoAck(true); b.setAutoAck(true);
  uint8_t addr[6] = {0xE7, 0xE7, 0xE7, 0xE7, 0xE7};
  a.openWritingPipe(addr); a.stopListening();
  b.openReadingPipe(1, addr); b.startListening();
  int sent = 0, recv = 0;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t pkt = 0xD0000000u | ((uint32_t)tx << 24) | (i & 0xFFFFFFu);
    if (a.write(&pkt, sizeof(pkt))) ++sent;
    delay(2);
    while (b.available()) {
      uint32_t v = 0;
      b.read(&v, sizeof(v));
      if (++recv <= 3) {
        Serial.printf("  #%d->#%d pkt %08lX rpd=%d\n", tx, rx, (unsigned long)v,
                      (int)b.testRPD());
      }
    }
  }
  Serial.printf("NRF #%d->#%d @%luMHz: sent=%d recv=%d/%lu\n", tx, rx,
                (unsigned long)(hz / 1000000UL), sent, recv, (unsigned long)count);
  a.stopListening(); b.stopListening();
  return true;
}

static void cmdNrfPairDirected(int tx, int rx, uint32_t count) {
  if (tx < 1 || tx > 3 || rx < 1 || rx > 3 || tx == rx || count == 0) {
    Serial.println("usage: nrfpair <tx> <rx> [count]   (1..3, e.g. nrfpair 1 2 100)");
    return;
  }
  Serial.printf("NRF directed link #%d -> #%d, %lu packets, ch76, 1Mbps, PA_MIN\n", tx, rx,
                (unsigned long)count);
  if (tx == 2 || rx == 2) Serial.println("note: #2 uses CE47/CSN48 (GPS pins must be idle)");
  if (tx == 3 || rx == 3) Serial.println("note: #3 uses CE14/CSN21 (IR must be idle)");
  nrfAllDeselect();
  SPI.begin(PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI, NRF_CSN_PINS[rx - 1]);
  if (!nrfPairOnce(tx, rx, count, 16000000UL)) {
    Serial.println("begin failed @16MHz; retry @4MHz");
    nrfAllDeselect();
    if (!nrfPairOnce(tx, rx, count, 4000000UL)) {
      Serial.println("give up; check both modules with `nrfdiag <n>` / `nrf <n>`");
    }
  }
  SPI.end();
  nrfAllDeselect();
}

// ── NRF24 raw-SPI 诊断(nrfdiag)────────────────────────────────────────
// 目的:把「SPI 总线/探针代码路径」和「#1 那一颗模块/焊点/供电」分开。
// 只用 CE/CSN 与共享 SPI 读寄存器;不跑 IR/GPS 功能,14/21/47/48 仅作 NRF CE/CSN。
// 与 cmdNrf 的区别:不经过 RF24 库初始化(它只回报 begin/isChipConnected),
// 这里直接给出原始寄存器、MISO 空闲/拉低电平和 1/4/8 MHz 对照。
// CE/CSN 复用上面 cmdNrf 前的 NRF_CE_PINS / NRF_CSN_PINS 与 nrfAllDeselect()。
static const char* const NRF_DIAG_LABEL[3] = {"#1", "#2", "#3"};
static const char* const NRF_DIAG_MAP[3] = {"CE15/CSN4", "CE47/CSN48", "CE14/CSN21"};
static const uint32_t NRF_DIAG_HZ[3] = {1000000UL, 4000000UL, 8000000UL};
static const char* const NRF_DIAG_HZ_TXT[3] = {"1MHz", "4MHz", "8MHz"};

struct NrfDiagSpeed {
  uint8_t status;
  uint8_t config;
  uint8_t aw;
  uint8_t rfch;
  uint8_t rfsetup;
  uint8_t rw;
  bool rwTested;
  bool ok;
};

struct NrfDiagRadio {
  int ce;
  int csn;
  int misoHigh;      // CSN=H 时 32 次采样中的高电平次数
  int csnHighLevel;
  int csnLowLevel;
  NrfDiagSpeed sp[3];
  int okCount;
  bool plausible;
};

static uint8_t nrfDiagRead(uint8_t csn, uint8_t reg, uint8_t* statusByte) {
  digitalWrite(csn, LOW);
  delayMicroseconds(3);
  uint8_t st = SPI.transfer(reg);   // 首字节是 STATUS
  uint8_t v = SPI.transfer(0xFF);
  digitalWrite(csn, HIGH);
  delayMicroseconds(3);
  if (statusByte) *statusByte = st;
  return v;
}

static void nrfDiagWrite(uint8_t csn, uint8_t reg, uint8_t val) {
  digitalWrite(csn, LOW);
  delayMicroseconds(3);
  SPI.transfer((uint8_t)(reg | 0x20));
  SPI.transfer(val);
  digitalWrite(csn, HIGH);
  delayMicroseconds(3);
}

static void nrfDiagMisoTest(NrfDiagRadio* r) {
  // 清 STATUS 的 IRQ 位,使「有芯片时 CSN 拉低 → MISO 输出 STATUS 最高位(0)」可复现。
  SPI.beginTransaction(SPISettings(1000000UL, MSBFIRST, SPI_MODE0));
  nrfDiagWrite(r->csn, 0x07, 0x70);
  SPI.endTransaction();
  int hi = 0;
  for (int i = 0; i < 32; ++i) {
    hi += digitalRead(PIN_CC_MISO) ? 1 : 0;
    delayMicroseconds(30);
  }
  r->misoHigh = hi;
  digitalWrite(r->csn, HIGH);
  delayMicroseconds(20);
  r->csnHighLevel = digitalRead(PIN_CC_MISO);
  digitalWrite(r->csn, LOW);   // 选中但不打时钟,只看 MISO 是否被驱动
  delayMicroseconds(10);
  r->csnLowLevel = digitalRead(PIN_CC_MISO);
  digitalWrite(r->csn, HIGH);
  delayMicroseconds(20);
}

static void nrfDiagSweep(NrfDiagRadio* r) {
  r->okCount = 0;
  r->plausible = false;
  for (int i = 0; i < 3; ++i) {
    NrfDiagSpeed& o = r->sp[i];
    o.rwTested = false;
    o.rw = 0;
    uint8_t st = 0;
    SPI.beginTransaction(SPISettings(NRF_DIAG_HZ[i], MSBFIRST, SPI_MODE0));
    o.config = nrfDiagRead(r->csn, 0x00, &st);
    o.status = nrfDiagRead(r->csn, 0x07, &st);
    o.aw = nrfDiagRead(r->csn, 0x03, &st);
    o.rfch = nrfDiagRead(r->csn, 0x05, &st);
    o.rfsetup = nrfDiagRead(r->csn, 0x06, &st);
    // 只对"寄存器看起来合理"的芯片做写回读,避免在无模块时写垃圾;0x2A=42 通道,
    // 写完立刻恢复原值(原值 >0x7D 时不写),不会把 chip 留在无效通道。
    if (o.aw >= 1 && o.aw <= 3 && o.rfch <= 0x7D) {
      nrfDiagWrite(r->csn, 0x05, 0x2A);
      o.rw = nrfDiagRead(r->csn, 0x05, &st);
      nrfDiagWrite(r->csn, 0x05, o.rfch);
      o.rwTested = true;
    }
    SPI.endTransaction();
    o.ok = (o.aw >= 1 && o.aw <= 3) && (o.rfch <= 0x7D) &&
           (!o.rwTested || o.rw == 0x2A);
    if (o.ok) ++r->okCount;
    if (o.aw >= 1 && o.aw <= 3) r->plausible = true;
  }
}

static bool nrfDiagAllBytes(const NrfDiagRadio& r, uint8_t v) {
  for (int i = 0; i < 3; ++i) {
    const NrfDiagSpeed& o = r.sp[i];
    if (o.config != v || o.status != v || o.aw != v || o.rfch != v || o.rfsetup != v) return false;
    if (o.rwTested && o.rw != v) return false;
  }
  return true;
}

static const char* nrfDiagVerdict(const NrfDiagRadio& r) {
  if (r.okCount == 3) return "OK";
  if (r.okCount > 0) return "PARTIAL_SPEED";
  if (nrfDiagAllBytes(r, 0xFF)) return "NO_MISO_DRIVE";
  if (nrfDiagAllBytes(r, 0x00)) return "MISO_STUCK_LOW";
  if (r.plausible) return "REG_OK_RW_FAIL";
  return "GARBAGE";
}

static void nrfDiagPrint(int idx, const NrfDiagRadio& r) {
  Serial.printf("%s %s\n", NRF_DIAG_LABEL[idx], NRF_DIAG_MAP[idx]);
  Serial.printf("  MISO idle(csn=H)=%d (%d/32 high); csn H->L %d->%d%s\n", r.csnHighLevel,
                r.misoHigh, r.csnHighLevel, r.csnLowLevel,
                (r.csnHighLevel && !r.csnLowLevel) ? " (driven low)" : "");
  for (int i = 0; i < 3; ++i) {
    const NrfDiagSpeed& o = r.sp[i];
    if (o.rwTested)
      Serial.printf("  @%-4s st=%02X cfg=%02X aw=%02X ch=%02X set=%02X rw=%02X %s\n",
                    NRF_DIAG_HZ_TXT[i], o.status, o.config, o.aw, o.rfch, o.rfsetup, o.rw,
                    o.ok ? "ok" : "FAIL");
    else
      Serial.printf("  @%-4s st=%02X cfg=%02X aw=%02X ch=%02X set=%02X rw=-- %s\n",
                    NRF_DIAG_HZ_TXT[i], o.status, o.config, o.aw, o.rfch, o.rfsetup,
                    o.ok ? "ok" : "FAIL");
  }
  Serial.printf("  => %s (ok %d/3)\n", nrfDiagVerdict(r), r.okCount);
}

static void cmdNrfDiag(int only) {
  if (only < 0 || only > 3) {
    Serial.println("usage: nrfdiag [1|2|3]   (no arg = all three)");
    return;
  }
  Serial.println("=== NRF diag: raw SPI regs @1/4/8MHz + MISO levels (no IR/GPS traffic) ===");
  SPI.end();
  delay(5);
  nrfAllDeselect();
  pinMode(PIN_CC_MISO, INPUT);
  delay(3);
  int misoFloat = digitalRead(PIN_CC_MISO);
  pinMode(PIN_CC_MISO, INPUT_PULLUP);
  delay(3);
  int misoPullup = digitalRead(PIN_CC_MISO);
  pinMode(PIN_CC_MISO, INPUT_PULLDOWN);
  delay(3);
  int misoPulldown = digitalRead(PIN_CC_MISO);
  pinMode(PIN_CC_MISO, INPUT);
  Serial.printf("bus sck=%d miso=%d mosi=%d; MISO pre-SPI float=%d pullup=%d pulldown=%d%s\n",
                PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI, misoFloat, misoPullup, misoPulldown,
                misoPullup ? "" : " (pullup=0: MISO shorted/held low!)");
  Serial.println("judge/speed: SETUP_AW 0x01..0x03 && RF_CH<=0x7D && 0x2A write reads back 0x2A");
  Serial.println("reset defaults: cfg=08 st=0E aw=03 ch=02 set=0F (may differ after nrf/nrfpair)");
  SPI.begin(PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI, NRF_CSN_PINS[0]);
  NrfDiagRadio res[3] = {};
  for (int i = 0; i < 3; ++i) {
    res[i] = NrfDiagRadio();
    res[i].ce = NRF_CE_PINS[i];
    res[i].csn = NRF_CSN_PINS[i];
    if (only && only != i + 1) continue;
    nrfAllDeselect();
    nrfDiagMisoTest(&res[i]);
    nrfDiagSweep(&res[i]);
  }
  for (int i = 0; i < 3; ++i) {
    if (only && only != i + 1) continue;
    nrfDiagPrint(i, res[i]);
  }
  Serial.println("summary:");
  for (int i = 0; i < 3; ++i) {
    if (only && only != i + 1) continue;
    Serial.printf("  %s %-12s ok=%d/3 csnH/L=%d/%d %s\n", NRF_DIAG_LABEL[i], NRF_DIAG_MAP[i],
                  res[i].okCount, res[i].csnHighLevel, res[i].csnLowLevel,
                  nrfDiagVerdict(res[i]));
  }
  Serial.println("if #2/#3 OK and #1 not: shared bus+probe code proven; fault is at #1 socket/module.");
  Serial.println("NO_MISO_DRIVE(all FF): MISO never driven -> module absent/mis-seated/unpowered/dead or CSN4 open.");
  Serial.println("MISO_STUCK_LOW(all 00): MISO clocked low -> short/held low, or floating low if pullup=0; check socket solder.");
  Serial.println("REG_OK_RW_FAIL/GARBAGE: answers but data unstable -> supply/solder/signal; retest at 1MHz.");
  Serial.println("next: move the known-good #2 module into socket #1 and rerun `nrfdiag 1`.");
  SPI.end();
  nrfAllDeselect();  // 离开时保持 CE=L / CSN=H,不把共享总线留在随机选通状态
}

static void cmdBatt() {
  pinMode(PIN_BATT, INPUT);
  int raw = analogRead(PIN_BATT);
  uint32_t mv = analogReadMilliVolts(PIN_BATT);
  Serial.printf("BATT gpio2 raw=%d mv=%u\n", raw, (unsigned)mv);
}

static void cmdIp5306() {
  // IP5306 power management (found at 0x75 on this unit; docs said 0x55)
  Wire.begin(8, 9);
  Wire.setClock(100000);
  for (uint8_t r = 0x70; r <= 0x7F; ++r) {
    Wire.beginTransmission(0x75);
    Wire.write(r);
    if (Wire.endTransmission(false) != 0) { Serial.printf("IP5306 read 0x%02X failed\n", r); continue; }
    Wire.requestFrom((uint8_t)0x75, (uint8_t)1);
    if (Wire.available()) Serial.printf("IP5306 reg0x%02X=0x%02X\n", r, Wire.read());
  }
  Wire.end();
}

static void cmdIrRx(uint32_t sec) {
  IRrecv irrecv(PIN_IR_RX);
  irrecv.enableIRIn();
  Serial.printf("IR RX on GPIO%d for %lus\n", PIN_IR_RX, (unsigned long)sec);
  unsigned long t0 = millis();
  decode_results results;
  while (millis() - t0 < sec * 1000UL) {
    if (irrecv.decode(&results)) {
      Serial.printf("IR RX: %s", resultToHumanReadableBasic(&results).c_str());
      Serial.println();
      irrecv.resume();
    }
    delay(10);
  }
  irrecv.disableIRIn();
  Serial.println("IR RX done");
}

static void cmdIrTx() {
  IRsend irsend(PIN_IR_TX);
  irsend.begin();
  Serial.printf("IR TX NEC 0x20DF10EF on GPIO%d (watch phone camera)\n", PIN_IR_TX);
  irsend.sendNEC(0x20DF10EF, 32);
}

static void cmdLed(int r, int g, int b) {
  neopixelWrite(PIN_LED, r, g, b);
  Serial.printf("LED GPIO%d = %d,%d,%d\n", PIN_LED, r, g, b);
}

static void cmdBeep(int ms) {
  Serial.printf("BEEP GPIO2 %dms (shares battery ADC)\n", ms);
  tone(PIN_BATT, 4000, ms);
}

static void cmdHeap() {
  Serial.printf("heap free=%u min=%u maxblock=%u psram=%u\n", (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getMaxAllocHeap(),
                (unsigned)ESP.getPsramSize());
}

static void cmdWifi(const String& ssid, const String& pass) {
  WiFi.mode(WIFI_AP);
  bool ok = WiFi.softAP(ssid.c_str(), pass.c_str());
  Serial.printf("WIFI AP %s = %d ip=%s heap=%u\n", ssid.c_str(), (int)ok,
                WiFi.softAPIP().toString().c_str(), (unsigned)ESP.getFreeHeap());
}

// ── BLE minimal control probe ─────────────────────────────────────────
static NimBLEServer* s_bleServer = nullptr;
static volatile bool s_bleConn = false;
static volatile uint16_t s_bleMtu = 0;
static volatile int s_wrongPin = 0;
static volatile uint16_t s_connHandle = 0;

class BleServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* srv, ble_gap_conn_desc* desc) override {
    s_bleConn = true;
    s_connHandle = desc->conn_handle;
    s_bleMtu = srv->getPeerMTU(desc->conn_handle);
  }
  void onDisconnect(NimBLEServer*) override { s_bleConn = false; NimBLEDevice::startAdvertising(); }
};

class BlePinCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c) override {
    std::string v = c->getValue();
    if (v == "1234") {
      s_wrongPin = 0;
      c->setValue(std::string("OK"));
    } else {
      s_wrongPin++;
      c->setValue(std::string("ERR"));
      if (s_wrongPin >= 5 && s_bleServer) s_bleServer->disconnect(s_connHandle);
    }
    c->notify();
  }
};

static void cmdBle() {
  if (!s_bleServer) {
    NimBLEDevice::init("DIV-R1");
    NimBLEDevice::setMTU(247);
    s_bleServer = NimBLEDevice::createServer();
    s_bleServer->setCallbacks(new BleServerCB());
    NimBLEService* svc = s_bleServer->createService("6e400001-b5a3-f393-e0a9-e50e24dcca9e");
    NimBLECharacteristic* pin =
        svc->createCharacteristic("6e400002-b5a3-f393-e0a9-e50e24dcca9e",
                                  NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::READ |
                                      NIMBLE_PROPERTY::NOTIFY);
    pin->setCallbacks(new BlePinCB());
    pin->setValue(std::string("?"));
    svc->start();
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID("6e400001-b5a3-f393-e0a9-e50e24dcca9e");
    adv->setScanResponse(true);
    adv->start();
    Serial.println("BLE: adv as DIV-R1, PIN=1234, char ...0002 (5 wrong pin -> disconnect)");
  }
  Serial.println("BLE: connect with nRF Connect; Enter to stop, 120s timeout");
  unsigned long t0 = millis();
  bool lastConn = false;
  int lastWrong = 0;
  uint16_t lastMtu = 0;
  while (millis() - t0 < 120000UL) {
    if (s_bleConn != lastConn) {
      Serial.printf("BLE conn=%d mtu=%u heap=%u\n", (int)s_bleConn, (unsigned)s_bleMtu,
                    (unsigned)ESP.getFreeHeap());
      lastConn = s_bleConn;
    }
    if (s_bleMtu != lastMtu) {
      Serial.printf("BLE MTU=%u\n", (unsigned)s_bleMtu);
      lastMtu = s_bleMtu;
    }
    if (s_wrongPin != lastWrong) {
      Serial.printf("BLE wrong_pin=%d\n", s_wrongPin);
      lastWrong = s_wrongPin;
    }
    if (Serial.available()) {
      int c = Serial.read();
      if (c == 'q' || c == 'Q') break;
    }
    delay(20);
  }
  Serial.println("BLE probe done");
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("=== RF-Lab DIV V2 R1 probe ===");
  Serial.printf("reset reason=%d\n", (int)esp_reset_reason());
  tftInit();
  showMsg("R1 PROBE READY");
  Serial.printf("ready_ms=%lu\n", (unsigned long)millis());
  printHelp();
}

static void dispatch(String line) {
  line.trim();
  if (!line.length()) return;
  Serial.printf("> %s\n", line.c_str());
  int sp1 = line.indexOf(' ');
  String cmd = sp1 < 0 ? line : line.substring(0, sp1);
  String arg = sp1 < 0 ? "" : line.substring(sp1 + 1);
  cmd.toLowerCase();
  if (cmd == "help") { printHelp(); }
  else if (cmd == "id") { cmdId(); }
  else if (cmd == "i2c") { cmdI2c(); }
  else if (cmd == "pcf") { cmdPcf(arg.length() ? arg.toInt() : 60); }
  else if (cmd == "pcftest") { cmdPcfTest(); }
  else if (cmd == "touch") { cmdTouch(); }
  else if (cmd == "touchcal") { cmdTouchCal(); }
  else if (cmd == "touchmap") { cmdTouchMap(); }
  else if (cmd == "sd") { cmdSd(); }
  else if (cmd == "sdhot") { cmdSdHot(); }
  else if (cmd == "cc1101") { cmdCc1101(); }
  else if (cmd == "cc1101rx") { cmdCc1101Rx(arg.length() ? arg.toInt() : 3, false); }
  else if (cmd == "cc1101rxreplay") { cmdCc1101Rx(arg.length() ? arg.toInt() : 6, true); }
  else if (cmd == "cc1101replay") { cmdCc1101Replay(); }
  else if (cmd == "nrf") { cmdNrf(arg.toInt()); }
  else if (cmd == "nrfdiag") { cmdNrfDiag(arg.length() ? arg.toInt() : 0); }
  else if (cmd == "nrfpair") {
    // nrfpair                  -> #2<->#3 双向 50 包(原行为)
    // nrfpair 100              -> 旧式:双向 100 包
    // nrfpair 1 2 [n]          -> 定向 #1->#2(n 默认 50)
    int sp1 = arg.indexOf(' ');
    if (!arg.length()) {
      cmdNrfPairDefault(50);
    } else if (sp1 < 0) {
      cmdNrfPairDefault(arg.toInt() > 0 ? (uint32_t)arg.toInt() : 50);
    } else {
      String rest = arg.substring(sp1 + 1);
      rest.trim();  // 容忍多个空格
      int first = arg.substring(0, sp1).toInt();
      if (first < 1 || first > 3) {
        // 兼容旧式 nrfpair <count> [pa](如证据里的 `nrfpair 50 3`)
        int pa = rest.length() ? rest.toInt() : (int)RF24_PA_MIN;
        if (pa < 0) pa = 0;
        if (pa > 3) pa = 3;
        cmdNrfPairDefault(first > 0 ? (uint32_t)first : 50, (uint8_t)pa);
      } else {
        int sp2 = rest.indexOf(' ');
        int tx = first;
        int rx = (sp2 < 0 ? rest : rest.substring(0, sp2)).toInt();
        long c = sp2 < 0 ? 50 : rest.substring(sp2 + 1).toInt();
        cmdNrfPairDirected(tx, rx, c > 0 ? (uint32_t)c : 50);
      }
    }
  }
  else if (cmd == "batt") { cmdBatt(); }
  else if (cmd == "ip5306") { cmdIp5306(); }
  else if (cmd == "irrx") { cmdIrRx(arg.length() ? arg.toInt() : 30); }
  else if (cmd == "irtx") { cmdIrTx(); }
  else if (cmd == "led") {
    int a = 0, b = 0, c = 0;
    sscanf(arg.c_str(), "%d %d %d", &a, &b, &c);
    cmdLed(a, b, c);
  }
  else if (cmd == "beep") { cmdBeep(arg.length() ? arg.toInt() : 200); }
  else if (cmd == "ble") { cmdBle(); }
  else if (cmd == "heap") { cmdHeap(); }
  else if (cmd == "wifi") {
    String ssid = "DIV-R1", pass = "r1test1234";
    int s = arg.indexOf(' ');
    if (s > 0) { ssid = arg.substring(0, s); pass = arg.substring(s + 1); }
    cmdWifi(ssid, pass);
  }
  else { Serial.printf("unknown: %s (help)\n", cmd.c_str()); }
}

void loop() {
  static String buf;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (buf.length()) { dispatch(buf); buf = ""; }
    } else if (buf.length() < 120) {
      buf += c;
    }
  }
  delay(5);
}
