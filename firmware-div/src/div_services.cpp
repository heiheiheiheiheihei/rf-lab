// Service dispatcher: owns the service table and the public API declared in
// div_services.h. Individual services live in div_svc_*.cpp.
#include "div_services.h"

#include <stdio.h>
#include <string.h>

#include "div_svc.h"
#include "div_rt.h"

namespace divsvc {
namespace {

const Service* const kServices[] = {
    &kSysService, &kWifiService, &kBleService, &kNrfService,
    &kSubghzService, &kIrService,
};
constexpr int kServiceCount = static_cast<int>(sizeof(kServices) / sizeof(kServices[0]));

const Service* findOwner(const char* tool) {
  for (int i = 0; i < kServiceCount; ++i)
    if (kServices[i]->owns(tool)) return kServices[i];
  return nullptr;
}

}  // namespace

void beginAll() {
  for (int i = 0; i < kServiceCount; ++i)
    if (kServices[i]->begin) kServices[i]->begin();
}

void tickAll(uint32_t now) {
  for (int i = 0; i < kServiceCount; ++i)
    if (kServices[i]->tick) kServices[i]->tick(now);
}

uint16_t dispatch(const divcore::CmdIn& cmd, char* why, size_t whyN,
                  const char** busyGroup) {
  const Service* s = findOwner(cmd.tool);
  if (!s) {
    if (why && whyN) snprintf(why, whyN, "no-service");
    return divcore::UNSUPPORTED;
  }
  if (!s->dispatch) {
    if (why && whyN) snprintf(why, whyN, "no-dispatch");
    return divcore::UNSUPPORTED;
  }
  // Stop must always reach its service (contract §3.6: idempotent, even when
  // the tool itself holds the group). Other actions stay gated by the group.
  const divcore::ToolDef* td = divcore::findTool(cmd.tool);
  const divcore::ActionDef* ad = td ? divcore::findAction(*td, cmd.action) : nullptr;
  const bool isStop = ad && ad->stop;
  const uint8_t groups = divrt::groupsFor(cmd.tool);
  if (!isStop && groups && (divrt::heldGroups() & groups)) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    return divcore::BUSY;
  }
  return s->dispatch(cmd, why, whyN, busyGroup);
}

namespace {

// Row emitters per table tool. Values follow each tool's stream.fields order:
//   wifi.scan / tools.sd_manager / subghz.saved / ble.scan / nrf.scanner
enum TableKind : uint8_t { T_NONE = 0, T_WIFI, T_BLE, T_NRF, T_SD };

TableKind tableOf(const char* tool) {
  if (!tool) return T_NONE;
  if (strcmp(tool, "wifi.scan") == 0 || strcmp(tool, "wifi.wps_scan") == 0) return T_WIFI;
  if (strcmp(tool, "ble.scan") == 0 || strcmp(tool, "ble.airtag_sniff") == 0 ||
      strcmp(tool, "ble.skimmer") == 0) return T_BLE;
  if (strcmp(tool, "nrf.scanner") == 0) return T_NRF;
  if (strcmp(tool, "subghz.saved") == 0 || strcmp(tool, "ir.saved") == 0 ||
      strcmp(tool, "tools.sd_manager") == 0) return T_SD;
  return T_NONE;
}

uint32_t nrfBusyChannels() {
  const NrfInfo& inf = nrfInfo();
  uint32_t n = 0;
  for (int c = 1; c < 128; ++c)
    if (inf.hits[c]) ++n;
  return n;
}

}  // namespace

bool rowsJson(const char* tool, uint32_t page, uint32_t pageSize,
              divcore::Json* j, uint32_t* total) {
  const TableKind kind = tableOf(tool);
  if (kind == T_NONE) return false;
  uint32_t n = 0;
  switch (kind) {
    case T_WIFI: n = static_cast<uint32_t>(wifiRows()); break;
    case T_BLE: n = static_cast<uint32_t>(bleRows()); break;
    case T_NRF: n = nrfBusyChannels(); break;
    case T_SD: n = static_cast<uint32_t>(sdRows()); break;
    default: break;
  }
  if (total) *total = n;
  if (!j || pageSize == 0) return true;
  const uint32_t start = page * pageSize;
  j->ch('[');
  bool first = true;
  uint32_t emitted = 0;
  if (kind == T_NRF) {
    const NrfInfo& inf = nrfInfo();
    uint32_t idx = 0;
    for (int c = 1; c < 128 && emitted < pageSize; ++c) {
      if (!inf.hits[c]) continue;
      if (idx++ < start) continue;
      if (!first) j->ch(',');
      first = false;
      j->ch('['); j->unum(static_cast<unsigned>(c)); j->ch(',');
      j->unum(inf.hits[c]); j->ch(']');
      ++emitted;
    }
  } else {
    for (uint32_t i = start; i < n && emitted < pageSize; ++i, ++emitted) {
      if (!first) j->ch(',');
      first = false;
      if (kind == T_WIFI) {
        const ApRow* r = wifiRow(static_cast<int>(i));
        if (!r) continue;
        j->ch('['); j->str(r->ssid); j->ch(','); j->num(r->rssi); j->ch(',');
        j->unum(r->ch); j->ch(','); j->str(r->auth); j->ch(']');
      } else if (kind == T_BLE) {
        const BleRow* r = bleRow(static_cast<int>(i));
        if (!r) continue;
        j->ch('['); j->str(r->name); j->ch(','); j->num(r->rssi); j->ch(',');
        j->str(r->mac); j->ch(']');
      } else {
        const SdRow* r = sdRow(static_cast<int>(i));
        if (!r) continue;
        j->ch('['); j->str(r->name); j->ch(','); j->unum(r->size); j->ch(']');
      }
    }
  }
  j->ch(']');
  return true;
}

size_t statusJson(const char* tool, char* out, size_t n) {
  const Service* s = findOwner(tool);
  if (!s || !s->status) {
    if (n) snprintf(out, n, "{}");
    return 2;
  }
  return s->status(tool, out, n);
}

}  // namespace divsvc
