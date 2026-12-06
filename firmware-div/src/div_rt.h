// DIV runtime glue: caps snapshot, resource groups, tool state, events, tick.
// Contract docs/06-div-ui-contract.md §2/§3; design docs/mvp1-design.md §2–§3.
#pragma once
#include <stdint.h>
#include <stddef.h>

#include "div_core.h"

namespace divrt {

// Resource groups (§2.4). Services hold groups while they exclude a bus/radio.
enum Group : uint8_t { GRP_RADIO = 1u << 0, GRP_SPI = 1u << 1, GRP_IR = 1u << 2 };
// Tool id → group mask (0 = no exclusive resource).
uint8_t groupsFor(const char* toolId);

void begin();
void tick();

uint32_t caps();
bool httpTaskActive();
bool sdPresent();

bool acquire(uint8_t groups, const char* owner);
void release(const char* owner);
uint8_t heldGroups();
const char* heldNames();
const char* owner();

void setTool(const char* id, const char* state, uint8_t armed = 0,
             uint16_t progress = 0, uint32_t elapsedMs = 0);
void emit(const char* kind, const char* tool, const char* action, uint32_t cseq,
          uint8_t ok, uint16_t code, const char* line, const char* data = "{}",
          uint32_t ms = 0);
void emitDone(const char* tool, const char* action, uint32_t cseq, uint8_t ok,
              uint16_t code, const char* line, const char* data = "{}", uint32_t ms = 0);

// Hello metadata for the current build.
divcore::HelloInfo hello();

void setTransportClient(int delta);   // SSE/BLE counters for state.conn_drop
void noteConnDrop();
uint32_t bootMs();

}  // namespace divrt
