// DIV services: six non-blocking classes for the descriptor-backed panels
// (wifi/ble/nrf/subghz/ir/sys). Implemented in div_svc_*.cpp.
#pragma once
#include <stdint.h>
#include <stddef.h>

#include "div_core.h"

namespace divsvc {

void beginAll();
void tickAll(uint32_t now);

// Validate + queue an action. Returns divcore::OK when accepted; otherwise a
// code (BUSY/CAP_MISSING/UNSUPPORTED/...) and fills why/busyGroup.
uint16_t dispatch(const divcore::CmdIn& cmd, char* why, size_t whyN,
                  const char** busyGroup);

// Live status object body for a tool ("{"state":"idle",...}") or "{}".
size_t statusJson(const char* tool, char* out, size_t n);

// Table snapshot for `get rows` (contract §3.7). Writes a JSON array of row
// arrays following the tool's `stream.fields` order and returns true; `total`
// gets the full row count before paging. When `j` is null only the count is
// computed (the transport needs `n`/`pages` before it can write the envelope).
bool rowsJson(const char* tool, uint32_t page, uint32_t pageSize,
              divcore::Json* j, uint32_t* total);

// Snapshot rows for TFT/Web specialized panels.
struct ApRow { char ssid[33]; int16_t rssi; uint16_t ch; char auth[10]; uint8_t bssid[6]; };
int wifiRows();
const ApRow* wifiRow(int i);

struct BleRow { char name[24]; char mac[18]; int16_t rssi; };
int bleRows();
const BleRow* bleRow(int i);

struct NrfInfo { uint16_t hits[128]; uint8_t running; };
const NrfInfo& nrfInfo();

struct IrInfo { char proto[16]; uint16_t bits; uint32_t value; uint8_t valid; };
const IrInfo& irInfo();

struct SubghzInfo { uint32_t pulses; int16_t rssi; uint8_t ready; uint8_t replaying; };
const SubghzInfo& subghzInfo();

struct SdRow { char name[40]; uint32_t size; };
int sdRows();
const SdRow* sdRow(int i);

// Bench-only diagnostics for the Sub-GHz service (serial debug commands).
void subghzDebugEdges();
// Bench diagnostics: one JSON-ish line with the CC1101 registers that decide
// "does the radio answer at all", and a manual SPI kick for a latched SO line.
void subghzDebugProbe();
void subghzDebugRssi(float mhz, float bwKhz = 0.0f);
void subghzDebugProfile(const char* args);
void subghzSetNoSave(bool on);
void subghzSetAgc(uint8_t v);
void subghzSetRawReplay(bool on);
void subghzDebugKick();
void subghzDebugTx();
void subghzDebugCode(const char* hex);
void subghzDebugRead(const char* name);
void subghzDebugSave(const char* name);
void subghzDebugFsub(const char* name);
void subghzDebugSubload(const char* name);
void subghzDebugDecode(uint8_t repeat = 1);

}  // namespace divsvc
