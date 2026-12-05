// C3 2.4GHz 监听:WiFi promiscuous 计数 + BLE 扫描。
// 能看 DIV 的 WiFi/BLE;不能解 NRF24 的 GFSK 包(C3 没有宽带 SDR/IQ)。
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <NimBLEDevice.h>

static volatile uint32_t s_mgmt = 0, s_data = 0, s_beacon = 0, s_total = 0;
static char s_ssid[33] = {0};
static uint8_t s_bssid[6] = {0};
static int8_t s_rssi = 0;

static void snifferCB(void* buf, wifi_promiscuous_pkt_type_t type) {
  const wifi_promiscuous_pkt_t* pkt = (const wifi_promiscuous_pkt_t*)buf;
  const uint8_t* f = pkt->payload;
  uint16_t len = pkt->rx_ctrl.sig_len;
  s_total++;
  if (type == WIFI_PKT_MGMT) {
    s_mgmt++;
    if (len >= 36) {
      uint8_t subtype = (f[0] >> 4) & 0x0F;
      if (subtype == 8) {  // beacon
        s_beacon++;
        if (!s_ssid[0]) {
          int off = 36;
          while (off + 2 < len) {
            uint8_t id = f[off], l = f[off + 1];
            if (id == 0 && l > 0 && l < 33 && off + 2 + l <= len) {
              memcpy(s_ssid, f + off + 2, l);
              s_ssid[l] = 0;
              memcpy(s_bssid, f + 10, 6);
              s_rssi = pkt->rx_ctrl.rssi;
              break;
            }
            off += 2 + l;
          }
        }
      }
    }
  } else if (type == WIFI_PKT_DATA) {
    s_data++;
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("=== C3 2.4GHz WiFi/BLE monitor ===");
  Serial.printf("chip=%s heap=%u\n", ESP.getChipModel(), (unsigned)ESP.getFreeHeap());
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  esp_wifi_set_promiscuous_rx_cb(snifferCB);
  esp_err_t e = esp_wifi_set_promiscuous(true);
  esp_err_t c = esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
  Serial.printf("promiscuous=%d channel1=%d\n", (int)e, (int)c);

  unsigned long t0 = millis();
  while (millis() - t0 < 20000) {
    if ((millis() - t0) % 2000 < 50) {
      Serial.printf("t=%lus total=%lu mgmt=%lu data=%lu beacon=%lu ssid=%s\n",
                    (unsigned long)((millis() - t0) / 1000), (unsigned long)s_total,
                    (unsigned long)s_mgmt, (unsigned long)s_data, (unsigned long)s_beacon,
                    s_ssid[0] ? s_ssid : "-");
      delay(60);
    }
  }
  if (s_ssid[0]) {
    Serial.printf("DIV AP: ssid=%s bssid=%02x:%02x:%02x:%02x:%02x:%02x rssi=%d\n", s_ssid,
                  s_bssid[0], s_bssid[1], s_bssid[2], s_bssid[3], s_bssid[4], s_bssid[5],
                  s_rssi);
  } else {
    Serial.println("no beacon/SSID captured");
  }
  esp_wifi_set_promiscuous(false);

  NimBLEDevice::init("C3-SNIFF");
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  NimBLEScanResults res = scan->start(5, false);
  for (int i = 0; i < res.getCount(); ++i) {
    NimBLEAdvertisedDevice d = res.getDevice(i);
    if (d.haveName() && d.getName() == "DIV-R1") {
      Serial.printf("DIV BLE: %s rssi=%d\n", d.getAddress().toString().c_str(), d.getRSSI());
    }
  }
  scan->clearResults();
  Serial.printf("done heap=%u\n", (unsigned)ESP.getFreeHeap());
}

void loop() { delay(1000); }
