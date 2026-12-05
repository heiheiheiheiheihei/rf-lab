// Common service interface for div_services.cpp. Each service implementation is
// one translation unit; the lead owns the table, agents own their own files.
#pragma once
#include <stdint.h>
#include <stddef.h>

#include "div_core.h"

namespace divsvc {

struct Service {
  const char* name;   // "wifi"
  // True when this service handles the tool id (id prefix / explicit list).
  bool (*owns)(const char* tool);
  void (*begin)();
  void (*tick)(uint32_t now);
  // Queue/start one action. Returns divcore::OK when accepted; otherwise a code
  // and, for BUSY, the group name. Must not block (>10 ms) beyond validation.
  uint16_t (*dispatch)(const divcore::CmdIn& cmd, char* why, size_t whyN,
                       const char** busyGroup);
  // Live status object body for a tool, e.g. {"state":"idle","rssi":-90}.
  size_t (*status)(const char* tool, char* out, size_t n);
};

// Provided by each div_svc_*.cpp:
extern const Service kWifiService;
extern const Service kBleService;
extern const Service kNrfService;
extern const Service kSubghzService;
extern const Service kIrService;
extern const Service kSysService;

}  // namespace divsvc
