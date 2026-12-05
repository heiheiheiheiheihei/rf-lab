// RF-Lab · C3 互测探针
// 作用:作为 BLE central 连接 DIV 的 DIV-R1,测 MTU / 5 次错 PIN;
//       同时作为 WiFi STA 连 DIV 的 AP,验证 AP + BLE 共存。
// 只用于 R1-12,不进入产品固件。
#include <Arduino.h>
#include <WiFi.h>
#include <NimBLEDevice.h>

static const char* SERVICE_UUID = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
static const char* CHAR_UUID    = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";

static volatile bool s_bleConn = false;
static NimBLEAddress s_divAddr;
static bool s_found = false;

static void notifyCB(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  Serial.printf("BLE notify: %.*s\n", (int)len, (const char*)data);
}

class ClientCB : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient* c) override {
    s_bleConn = true;
    Serial.printf("BLE connected, mtu=%u\n", c->getMTU());
  }
  void onDisconnect(NimBLEClient*) override {
    s_bleConn = false;
    Serial.println("BLE disconnected by peer");
  }
};

static void connectDiv() {
  for (int attempt = 1; attempt <= 10 && !s_found; ++attempt) {
    Serial.printf("BLE scan #%d for DIV-R1...\n", attempt);
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);
    NimBLEScanResults results = scan->start(5, false);
    for (int i = 0; i < results.getCount(); ++i) {
      NimBLEAdvertisedDevice dev = results.getDevice(i);
      if (dev.haveName() && dev.getName() == "DIV-R1") {
        s_divAddr = dev.getAddress();
        s_found = true;
        Serial.printf("found DIV-R1 %s rssi=%d\n", s_divAddr.toString().c_str(), dev.getRSSI());
        break;
      }
    }
    scan->clearResults();
  }
  if (!s_found) { Serial.println("DIV-R1 not found"); return; }

  NimBLEClient* client = NimBLEDevice::createClient();
  client->setClientCallbacks(new ClientCB());
  if (!client->connect(s_divAddr)) {
    Serial.println("BLE connect failed");
    return;
  }
  delay(500);
  Serial.printf("BLE MTU after connect = %u\n", client->getMTU());
  Serial.printf("coexist: wifi=%d ip=%s rssi=%d heap=%u\n", (int)WiFi.status(),
                WiFi.localIP().toString().c_str(), WiFi.RSSI(), (unsigned)ESP.getFreeHeap());

  NimBLERemoteService* svc = client->getService(SERVICE_UUID);
  if (!svc) { Serial.println("BLE service missing"); return; }
  NimBLERemoteCharacteristic* chr = svc->getCharacteristic(CHAR_UUID);
  if (!chr) { Serial.println("BLE char missing"); return; }
  bool sub = chr->subscribe(true, notifyCB);
  Serial.printf("BLE subscribe=%d\n", (int)sub);

  bool ok = chr->writeValue("1234", true);
  Serial.printf("PIN correct write=%d connected=%d\n", (int)ok, (int)client->isConnected());
  delay(300);

  for (int i = 1; i <= 5; ++i) {
    bool w = chr->writeValue("0000", true);
    Serial.printf("PIN wrong #%d write=%d connected=%d\n", i, (int)w, (int)client->isConnected());
    delay(400);
  }
  delay(500);
  Serial.printf("after 5 wrong: connected=%d mtu=%u\n", (int)client->isConnected(),
                client->getMTU());
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("=== RF-Lab C3 mutual probe ===");
  Serial.printf("chip=%s heap=%u\n", ESP.getChipModel(), (unsigned)ESP.getFreeHeap());
  for (int i = 8; i > 0; --i) {
    Serial.printf("starting in %d...\n", i);
    delay(1000);
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin("DIV-R1", "r1test1234");
  Serial.println("WiFi STA connecting to DIV-R1...");

  NimBLEDevice::init("C3-R1");
  NimBLEDevice::setMTU(247);
  connectDiv();

  unsigned long t0 = millis();
  while (millis() - t0 < 15000 && WiFi.status() != WL_CONNECTED) {
    delay(200);
  }
  Serial.printf("WiFi status=%d ip=%s rssi=%d heap=%u\n", (int)WiFi.status(),
                WiFi.localIP().toString().c_str(), WiFi.RSSI(), (unsigned)ESP.getFreeHeap());
}

void loop() {
  static unsigned long last = 0;
  if (millis() - last > 3000) {
    last = millis();
    Serial.printf("state: wifi=%d ble=%d heap=%u\n", (int)WiFi.status(), (int)s_bleConn,
                  (unsigned)ESP.getFreeHeap());
  }
  delay(100);
}
