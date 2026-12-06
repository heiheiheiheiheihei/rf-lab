// R6 acceptance: C3 acts as the BLE central for the DIV console channel.
// Prints every reassembled JSON line; the host greps for hello/auth/tools/cmd
// ack/event/state. BLE only (no WiFi), so the DIV AP state stays untouched.
#include <Arduino.h>
#include <NimBLEDevice.h>

#ifndef PROBE_MTU
#define PROBE_MTU 247
#endif

static const char* SERVICE_UUID = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
static const char* RX_UUID      = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
static const char* TX_UUID      = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";

static NimBLEClient* s_client = nullptr;
static NimBLERemoteCharacteristic* s_rx = nullptr;
static volatile bool s_conn = false;
static volatile uint32_t s_lines = 0;
static char s_buf[1024];
static size_t s_len = 0;

static void feed(const uint8_t* d, size_t n) {
  for (size_t i = 0; i < n; ++i) {
    char c = static_cast<char>(d[i]);
    if (c == '\n') {
      s_buf[s_len] = '\0';
      if (s_len) {
        ++s_lines;
        Serial.printf("RX %s\n", s_buf);
      }
      s_len = 0;
      continue;
    }
    if (s_len + 1 < sizeof s_buf) s_buf[s_len++] = c;
  }
}

static void notifyCB(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  feed(data, len);
}

class ClientCB : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient*) override { s_conn = true; }
  void onDisconnect(NimBLEClient*) override { s_conn = false; Serial.println("EVT disconnect"); }
};

static NimBLEAddress s_addr;

static bool openLink() {
  s_client = NimBLEDevice::createClient();
  s_client->setClientCallbacks(new ClientCB());
  if (!s_client->connect(s_addr)) return false;
  delay(400);
  NimBLERemoteService* svc = s_client->getService(SERVICE_UUID);
  if (!svc) return false;
  s_rx = svc->getCharacteristic(RX_UUID);
  NimBLERemoteCharacteristic* tx = svc->getCharacteristic(TX_UUID);
  if (!s_rx || !tx) return false;
  return tx->subscribe(true, notifyCB);
}

static bool writeLine(const char* s) {
  if (!s_rx || !s_conn) return false;
  Serial.printf("TX %s\n", s);
  return s_rx->writeValue(reinterpret_cast<const uint8_t*>(s), strlen(s), true);
}

void setup() {
  Serial.begin(115200);
  delay(800);
  Serial.println();
  Serial.println("=== C3 BLE console probe (R6) ===");
  NimBLEDevice::init("C3-BLE-TEST");
  NimBLEDevice::setMTU(PROBE_MTU);

  NimBLEAddress addr;
  bool found = false;
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  for (int a = 0; a < 4 && !found; ++a) {
    Serial.printf("scan #%d\n", a + 1);
    NimBLEScanResults res = scan->start(5, false);
    for (int i = 0; i < res.getCount(); ++i) {
      NimBLEAdvertisedDevice d = res.getDevice(i);
      if (d.haveName() && d.getName() == "DIV-R1") {
        addr = d.getAddress();
        found = true;
        Serial.printf("found DIV-R1 %s rssi=%d\n", addr.toString().c_str(), d.getRSSI());
        break;
      }
    }
    scan->clearResults();
  }
  if (!found) {
    Serial.println("RESULT NO_DIV");
    return;
  }

  s_addr = addr;
  if (!openLink()) { Serial.println("RESULT CONNECT_FAIL"); return; }
  Serial.printf("connected mtu=%u\n", s_client->getMTU());
  Serial.println("subscribed");

  delay(700);                       // hello
  writeLine("{\"t\":\"cmd\",\"v\":1,\"cseq\":9,\"tool\":\"wifi.scan\",\"action\":\"scan\",\"params\":{}}");
  delay(600);                       // expect err AUTH_REQUIRED
  writeLine("{\"t\":\"auth\",\"pin\":\"1234\",\"cseq\":1}");
  delay(900);                       // auth ok
  writeLine("{\"t\":\"get\",\"v\":1,\"cseq\":2,\"what\":\"tools\",\"page\":0,\"page_size\":2}");
  delay(7000);                      // tools header + 2 descriptors (MTU 23)
  writeLine("{\"t\":\"cmd\",\"v\":1,\"cseq\":3,\"tool\":\"wifi.scan\",\"action\":\"scan\",\"params\":{}}");
  unsigned long t0 = millis();
  while (millis() - t0 < 12000) delay(100);   // ack + event + states
  Serial.printf("lines=%u heap=%u connected=%d\n", (unsigned)s_lines,
                (unsigned)ESP.getFreeHeap(), (int)s_conn);

  // 5 wrong PINs on a fresh (unauthenticated) link must drop it.
  s_client->disconnect();
  delay(900);
  Serial.println("reconnecting for wrong-PIN test");
  if (!openLink()) {
    Serial.println("wrong_pin_connected=reconnect_failed");
  } else {
    for (int i = 1; i <= 5; ++i) {
      writeLine("{\"t\":\"auth\",\"pin\":\"0000\",\"cseq\":20}");
      delay(400);
    }
    delay(1200);
    Serial.printf("wrong_pin_connected=%d\n", (int)s_conn);
  }
  Serial.println("RESULT DONE");
}

void loop() {
  static unsigned long last = 0;
  if (millis() - last > 3000) {
    last = millis();
    Serial.printf("alive lines=%u conn=%d\n", (unsigned)s_lines, (int)s_conn);
  }
  delay(100);
}
