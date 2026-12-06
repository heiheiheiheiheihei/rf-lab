// DIV network: AP fallback + optional STA uplink persisted in NVS.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace divnet {

// Bring up the console AP and, when credentials are stored, start the STA in
// AP+STA mode (non-blocking; AP stays as the fallback control path).
void begin();
// Load credentials without starting WiFi (called before the BLE stack decision).
void preload();

// Drives the STA connect/retry state machine. Called from divrt::tick().
void tick();

// Persist and start a STA connection. Returns false with `why` on bad input.
bool join(const char* ssid, const char* pass, char* why, size_t whyN);

// Forget the STA credentials and return to AP-only.
bool clear();

bool hasCreds();
const char* ssid();
void nvsTest();

}  // namespace divnet
