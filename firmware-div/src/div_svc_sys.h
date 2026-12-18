// SD access helper shared by the edge services (div_svc_subghz / div_svc_ir /
// div_svc_sys). Not part of the public service contract (div_services.h).
//
// Why this exists instead of calling SD.* directly: on the DIV V2 the microSD and
// the CC1101/nRF24 radios share one HSPI bus (SCK12 / MISO13 / MOSI11, SD CS10,
// CC1101 CS5, evidence 2026-12-05 §1.14/§3.1.4), and the mount is only healthy at
// 1 MHz (patch 0003). utils.cpp owns the pin/CS dance and the card-detect latch,
// so every SD touch here goes through isSDCardAvailable() / restoreSdAfterSharedSpi()
// rather than a bare SD.begin().
//
// Every function is bounded and synchronous: the service state machines call them
// from divrt::tick() only, never from dispatch().
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "div_services.h"

namespace divsvc {
namespace sdio {

enum Err : uint8_t { E_OK = 0, E_NOCARD, E_NODIR, E_IO, E_TOOBIG };

// Ensure FatFS is mounted right now. Cost: a few ms when already mounted; the
// first call after a radio action does one soft remount (~100 ms); a card in the
// slot whose mount died costs one full reclaim + remount. Returns false when the
// card-detect latch says "no card" (honest SD ABSENT, no fake success).
bool ready();

// Create one directory level (e.g. "/subghz") when missing.
Err ensureDir(const char* dir);

// Fill the shared SdRow table declared in div_services.h (capacity 32) with the
// files of `dir` whose name ends in `suffix` (nullptr = all). Returns the number
// of rows written, or -1 on error (then lastErr() says why).
int list(const char* dir, int maxRows, const char* suffix);
// Same, but accepting any of `suffixes` (nullptr / 0 = all files). Used by the
// Sub-GHz saved list, which holds both native .bin and Flipper .sub profiles.
int listAny(const char* dir, int maxRows, const char* const* suffixes, int suffixCount);

Err writeFile(const char* path, const void* data, size_t n);
Err readFile(const char* path, void* buf, size_t cap, size_t* outN);
Err removeFile(const char* path);

Err lastErr();
const char* errName(Err e);

}  // namespace sdio
}  // namespace divsvc
