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

size_t statusJson(const char* tool, char* out, size_t n) {
  const Service* s = findOwner(tool);
  if (!s || !s->status) {
    if (n) snprintf(out, n, "{}");
    return 2;
  }
  return s->status(tool, out, n);
}

}  // namespace divsvc
