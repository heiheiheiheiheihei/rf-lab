#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>

void setup() {
  Serial.begin(115200);
  delay(300);
  WiFi.mode(WIFI_AP);
  // Different subnet from the DIV console AP (192.168.4.1) so the DIV STA test
  // does not collide with its own fallback AP.
  WiFi.softAPConfig(IPAddress(192, 168, 9, 1), IPAddress(192, 168, 9, 1),
                    IPAddress(255, 255, 255, 0));
  WiFi.softAP("DIVTEST", "divtest123", 1, 0, 4);
  Serial.printf("AP READY ssid=DIVTEST pass=divtest123 ip=%s\n",
                WiFi.softAPIP().toString().c_str());
}

void loop() {
  if (Serial.available()) {
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line.startsWith("GET ") || line.startsWith("FETCH ")) {
      const int base = line.startsWith("GET ") ? 4 : 6;
      const int sp = line.indexOf(' ', base);
      const String ip = sp < 0 ? line.substring(base) : line.substring(base, sp);
      const String path = sp < 0 ? String("/api/state") : line.substring(sp + 1);
      const String url = "http://" + ip + path;
      HTTPClient h;
      h.setTimeout(5000);
      if (!h.begin(url)) {
        Serial.println("GETRESULT begin_fail");
      } else {
        const uint32_t t0 = millis();
        const int code = h.GET();
        const String body = h.getString();
        const uint32_t ms = millis() - t0;
        h.end();
        Serial.printf("GETRESULT code=%d len=%u ms=%u body=%.120s\n", code,
                      static_cast<unsigned>(body.length()), static_cast<unsigned>(ms),
                      body.c_str());
      }
    } else if (line.startsWith("POST ")) {
      const int sp = line.indexOf(' ', 5);
      const String ip = sp < 0 ? line.substring(5) : line.substring(5, sp);
      const String body = sp < 0 ? String("") : line.substring(sp + 1);
      HTTPClient h;
      h.setTimeout(5000);
      h.begin("http://" + ip + "/api/cmd");
      h.addHeader("Content-Type", "application/json");
      const int code = h.POST(body);
      const String resp = h.getString();
      h.end();
      Serial.printf("POSTRESULT code=%d len=%u body=%.320s\n", code,
                    static_cast<unsigned>(resp.length()), resp.c_str());
    } else if (line == "APINFO") {
      Serial.printf("APINFO stations=%d ip=%s\n", WiFi.softAPgetStationNum(),
                    WiFi.softAPIP().toString().c_str());
    }
  }
  delay(10);
}
