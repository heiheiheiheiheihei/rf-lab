// subghz.replay / subghz.saved / subghz.jam_detect — Sub-GHz edge service.
//
// Hardware (evidence 2026-12-05-div-v2-bringup.md §1.14, §3.1.4, §3.1.11):
//   CC1101 on the shared HSPI bus (SCK12 / MISO13 / MOSI11, CS5), PARTNUM 0x00,
//   VERSION 0x14, FREQ regs 10 B0 71 = 433.920 MHz, OOK raw RX/TX on GDO0 =
//   GPIO6 (SUBGHZ_TX_PIN on DIV V2). GDO2 = GPIO3 is not used by this service.
//
// WHY a local bounded SPI layer instead of ELECHOUSE_cc1101 / SmartRC:
//   every register helper in the vendored library starts with a busy-wait on MISO
//   and no timeout - `while (digitalRead(MISO_PIN));` in SpiWriteReg (line 175),
//   SpiWriteBurstReg (199), SpiStrobe (226), SpiReadReg (241), SpiReadBurstReg
//   (253), SpiReadStatus (269) of
//   lib/SmartRC-CC1101-Driver-Lib/ELECHOUSE_CC1101_SRC_DRV.cpp. Evidence §3.1.4:
//   the first R1 probe hung on the very first CC1101 command because MISO was not
//   driven. A stuck `while` inside divrt::tick() would freeze the shell, the HTTP
//   console and the task watchdog, so this service re-implements *the same*
//   register sequence with a bounded MISO wait per transfer. The sequence and the
//   GDO0 OOK framing are copied from the R1 probe
//   (firmware-div/probe/src/main.cpp -> cc1101OokConfig(), cmdCc1101Rx(),
//   cmdCc1101Replay()), which is the only CC1101 OOK path measured working on this
//   unit: 748 edges C3->DIV in an 8 s window and a replay the C3 received again.
//   The upstream RCSwitch-based replayat code (src/subghz.cpp sendSignal()) is NOT
//   reused: it only keeps a lossy protocol/value pair, while this service stores
//   raw edge durations so replay is waveform-level.
//
// CAPTURE is edge-timestamped by a GDO0 CHANGE interrupt, not by polling inside
// divrt::tick(). One OOK pulse is 380 us / 1013 us (evidence §3.1.11) while the
// gap between two tick() calls contains shell touch + PCF reads + HTTP work
// (hundreds of us .. ms), so a polled sampler would drop edges and record
// gap-stretched durations. The probe only ever captured correctly because it
// polled in a busy loop for the whole window - not an option for a console
// service. The ISR keeps capture non-blocking and gap-free; tick() only enforces
// the 10 s / 4096-edge bound and finalises. Timestamps come from micros() with
// ~2-5 us ISR latency, which is still coarse for waveforms whose pulses are below
// ~100 us (some 868 MHz encodings); pulses/frames are exported so the UI can show
// what was actually captured.
//
// REPLAY is bit-banged on GDO0 through the CC1101 TX path (IOCFG0 = 0x0E, STX),
// one captured frame per tick, bounded to 90 ms of signal per tick. A frame
// longer than that (or a capture with no detectable idle gap) is split across
// ticks; each split charges the boundary pulse with the loop latency, which is
// reported as "chunked":1 in the done data. Inter-frame idle captured in the
// recording is reproduced, so repeated frames keep their original spacing.
//
// File format written to /subghz/cap_<millis>.bin (little-endian), 14-byte header:
//   0..5  "DIVSG1"
//   6     version (1)
//   7     flags: bit0 = level of the first recorded segment (1 = HIGH)
//   8..9  edge count, u16 LE (<= 4096)
//   10..13 carrier, u32 LE (433920000)
// then edge_count x u16 LE durations in microseconds (capped at 65535). Levels
// alternate from flags.bit0 because only level *changes* are recorded. A file with
// no DIVSG1 header whose size is even and <= 8192 B is accepted as bare u16
// durations with the first level assumed HIGH (documented fallback); anything else
// is rejected with BAD_PARAM instead of replaying garbage.
//
// `capture` auto-saves when a card is present: the descriptor for subghz.replay
// has no `save` action, so this is the only way `/subghz/*.bin` (subghz.saved)
// ever gets a file. The done data reports saved:0|1.
//
// STOP: every session is stoppable. div_services.cpp lets actions with stop=1
// bypass the resource-group gate, so a stop is handled *before* the busy check
// here and terminates the running action with a terminal `done` event attributed
// to that action (its stored cseq), per contract §3.9. Sessions also self-limit
// (capture 10 s, jam_detect 30 s) so a lost link cannot leave the radio keyed.

#include <Arduino.h>
#include <RCSwitch.h>
#include <strings.h>
#include <SD.h>
#include <SPI.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "div_rt.h"
#include "div_services.h"
#include "div_svc.h"
#include "div_ev1527.h"
#include "div_brute.h"
#include "div_svc_sys.h"
#include "shared.h"
#include "utils.h"
#include "../lib/flipper_subghz/div_flipper_subghz.h"

namespace divsvc {
namespace {

// ── pins / radio constants ────────────────────────────────────────────────
constexpr uint8_t kCcSck = CC1101_SCK;
constexpr uint8_t kCcMiso = CC1101_MISO;
constexpr uint8_t kCcMosi = CC1101_MOSI;
constexpr uint8_t kCcCs = CC1101_CS;
constexpr uint8_t kGdo0 = SUBGHZ_TX_PIN;  // GPIO6: CC1101 async serial data pin
constexpr float kOokDefaultMhz = 433.92f;
constexpr uint32_t kOokDefaultHz = 433920000UL;
// Capture/replay frequency (315.00 / 433.92 MHz); the profile header stores it so
// a saved 315 capture replays on 315.
float s_freqMhz = kOokDefaultMhz;
uint32_t s_freqHz = kOokDefaultHz;
bool s_noSave = false;
uint8_t s_agc2 = 0x1C;
bool s_rawReplay = false;  // replay the captured edges instead of the synthesised frame  // AGCCTRL2 override for capture (bench gain experiments)

// ── software-defined RF profile ────────────────────────────────────────────
// Runtime-configurable transceiver settings so trying a new remote (frequency,
// modulation, data rate, RX filter, sync word, PA) does not need a rebuild.
// Defaults reproduce the R1 OOK setup: OOK, ~115 kbps, ~203 kHz RX filter,
// no sync, PA 0xC0, AGCCTRL2 0x1C.
struct RfProfile {
  uint8_t mod;  // 0=2FSK 1=GFSK 2=ASK/OOK 3=4FSK 4=MSK
  float rateKbps;
  float bwKhz;
  float devKhz;
  bool useSync;
  uint16_t syncWord;
  uint8_t pa;
};
RfProfile s_profile = {2, 115.0f, 203.0f, 47.6f, false, 0, 0xC0};

// CC1101 rate formula: R = (256 + DRATE_M) * 2^DRATE_E * f_xosc / 2^28.
void rateToRegs(float kbps, uint8_t& e, uint8_t& m) {
  const double R = static_cast<double>(kbps) * 1000.0;
  double bestE = 12, bestM = 34, bestErr = 1e30;
  for (int E = 0; E < 16; ++E) {
    double M = R * 268435456.0 / (26e6 * static_cast<double>(1 << E)) - 256.0;
    if (M < 0) M = 0;
    if (M > 255) continue;
    const double Rr = (256.0 + M) * static_cast<double>(1 << E) * 26e6 / 268435456.0;
    const double err = Rr > R ? Rr - R : R - Rr;
    if (err < bestErr) { bestErr = err; bestE = E; bestM = M; }
  }
  e = static_cast<uint8_t>(bestE);
  m = static_cast<uint8_t>(bestM + 0.5);
}

// RX filter BW: BW = f_xosc / (8 * (4 + CHANBW_M) * 2^CHANBW_E).
void bwToRegs(float khz, uint8_t& e, uint8_t& m) {
  const double BW = static_cast<double>(khz) * 1000.0;
  double bestE = 2, bestM = 0, bestErr = 1e30;
  for (int E = 0; E < 4; ++E)
    for (int M = 0; M < 4; ++M) {
      const double B = 26e6 / (8.0 * (4 + M) * static_cast<double>(1 << E));
      const double err = B > BW ? B - BW : BW - B;
      if (err < bestErr) { bestErr = err; bestE = E; bestM = M; }
    }
  e = static_cast<uint8_t>(bestE);
  m = static_cast<uint8_t>(bestM);
}

// FSK deviation: dev = f_xosc / 2^17 * (8 + DEVIATION_M) * 2^DEVIATION_E.
void devToRegs(float khz, uint8_t& e, uint8_t& m) {
  const double D = static_cast<double>(khz) * 1000.0;
  double bestE = 4, bestM = 7, bestErr = 1e30;
  for (int E = 0; E < 8; ++E)
    for (int M = 0; M < 8; ++M) {
      const double V = 26e6 / 131072.0 * (8 + M) * static_cast<double>(1 << E);
      const double err = V > D ? V - D : D - V;
      if (err < bestErr) { bestErr = err; bestE = E; bestM = M; }
    }
  e = static_cast<uint8_t>(bestE);
  m = static_cast<uint8_t>(bestM);
}

uint8_t modBits(uint8_t mod) {
  switch (mod) {
    case 0: return 0x00;  // 2-FSK
    case 1: return 0x10;  // GFSK
    case 3: return 0x40;  // 4-FSK
    case 4: return 0x70;  // MSK
    default: return 0x30;  // ASK/OOK
  }
}

constexpr uint16_t kMaxEdges = 4096;
constexpr uint32_t kCaptureMaxMs = 10000;
constexpr uint16_t kIdleGapUs = 3000;       // >= this ends a captured frame
constexpr uint16_t kMinEdgeUs = 70;         // glitches below this are merged away
constexpr uint32_t kStopIdleUs = 60000;     // 60 ms of silence ends a capture
constexpr uint8_t kMaxFrames = 32;
constexpr uint32_t kReplayChunkUs = 400000; // signal time per tick (frame at once)
constexpr uint32_t kJamSessionMs = 30000;   // self-limits (see header note)
constexpr uint32_t kJamPeriodMs = 100;
constexpr uint32_t kJamEventMs = 200;       // keeps rx events <= 5 Hz
constexpr int kJamWindow = 50;              // 50 x 100 ms = 5 s window
constexpr int kJamFloorDbm = -85;           // fixed floor reference (not calibrated)
constexpr uint32_t kTimeoutInitMs = 20;     // bring-up transfers
constexpr uint32_t kTimeoutFastMs = 3;      // per-sample status reads

constexpr char kSubDir[] = "/subghz";
constexpr size_t kHdrSize = 14;
static const char kMagic[6] = {'D', 'I', 'V', 'S', 'G', '1'};

// ── captured waveform (8 KB durations + 512 B level bits, static by design) ─
volatile uint16_t s_edgeUs[kMaxEdges];
volatile uint8_t s_edgeLvl[kMaxEdges / 8];
volatile uint16_t s_edgeCount = 0;
volatile uint32_t s_edgeLastUs = 0;
volatile uint8_t s_segLvl = 0;  // level of the segment currently being timed

inline uint16_t edgeDur(uint16_t i) { return s_edgeUs[i]; }
inline uint8_t edgeLvl(uint16_t i) { return (s_edgeLvl[i >> 3] >> (i & 7)) & 1u; }

// The ISR describes the segment that just ended (level + duration) and remembers
// the new level for the next one. Only level changes are recorded, so levels
// alternate from the first stored entry.
void IRAM_ATTR gdo0EdgeIsr() {
  const uint32_t now = micros();
  const uint32_t d = now - s_edgeLastUs;
  s_edgeLastUs = now;
  const uint8_t lvl = digitalRead(kGdo0) ? 1 : 0;
  const uint16_t n = s_edgeCount;
  if (n >= kMaxEdges) { s_segLvl = lvl; return; }
  // Drop the leading idle segment (capture armed while the carrier is quiet).
  if (n == 0 && d > 10000) { s_segLvl = lvl; return; }
  s_edgeUs[n] = static_cast<uint16_t>(d > 65535UL ? 65535UL : d);
  if (s_segLvl) s_edgeLvl[n >> 3] = static_cast<uint8_t>(s_edgeLvl[n >> 3] | (1u << (n & 7)));
  s_segLvl = lvl;
  s_edgeCount = static_cast<uint16_t>(n + 1);
}

// ── bounded CC1101 SPI ────────────────────────────────────────────────────
bool s_misoTimeout = false;

bool ccWaitMiso(uint32_t ms) {
  const uint32_t t0 = micros();
  while (digitalRead(kCcMiso)) {
    if (micros() - t0 > ms * 1000UL) {
      s_misoTimeout = true;
      return false;
    }
  }
  return true;
}

bool ccStrobe(uint8_t cmd, uint32_t toMs = kTimeoutInitMs) {
  s_misoTimeout = false;
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(kCcCs, LOW);
  const bool ok = ccWaitMiso(toMs);
  if (ok) SPI.transfer(cmd);
  digitalWrite(kCcCs, HIGH);
  SPI.endTransaction();
  return ok;
}

bool ccWriteReg(uint8_t addr, uint8_t val, uint32_t toMs = kTimeoutInitMs) {
  s_misoTimeout = false;
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(kCcCs, LOW);
  const bool ok = ccWaitMiso(toMs);
  if (ok) {
    SPI.transfer(static_cast<uint8_t>(addr & 0x3F));
    SPI.transfer(val);
  }
  digitalWrite(kCcCs, HIGH);
  SPI.endTransaction();
  return ok;
}

bool ccWriteBurst(uint8_t addr, const uint8_t* data, int n,
                  uint32_t toMs = kTimeoutInitMs) {
  s_misoTimeout = false;
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(kCcCs, LOW);
  const bool ok = ccWaitMiso(toMs);
  if (ok) {
    SPI.transfer(static_cast<uint8_t>(addr | 0x40));
    for (int i = 0; i < n; ++i) SPI.transfer(data[i]);
  }
  digitalWrite(kCcCs, HIGH);
  SPI.endTransaction();
  return ok;
}

bool ccReadRaw(uint8_t addr, uint8_t* out, uint32_t toMs = kTimeoutInitMs) {
  s_misoTimeout = false;
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(kCcCs, LOW);
  const bool ok = ccWaitMiso(toMs);
  if (ok) {
    SPI.transfer(addr);
    *out = SPI.transfer(0);
  }
  digitalWrite(kCcCs, HIGH);
  SPI.endTransaction();
  return ok;
}

bool ccReadStatus(uint8_t addr, uint8_t* out, uint32_t toMs = kTimeoutInitMs) {
  return ccReadRaw(static_cast<uint8_t>(addr | 0xC0), out, toMs);
}

// RSSI in dBm (CC1101 status 0x34: (int8)raw / 2 - 74).
int16_t ccRssiDbm(uint32_t toMs = kTimeoutFastMs) {
  uint8_t raw = 0;
  if (!ccReadStatus(0x34, &raw, toMs)) return 0;
  return static_cast<int16_t>(static_cast<int8_t>(raw) / 2 - 74);
}

// R1 probe OOK register set, byte-for-byte. ASK/OOK, no sync word, async serial
// with infinite packet length, PA table entry 0 = 0xC0 for TX.
const uint8_t kOokRegs[][2] = {
    {0x0B, 0x06}, {0x13, 0x02}, {0x14, 0xF8}, {0x0A, 0x00}, {0x15, 0x47},
    {0x21, 0x56}, {0x18, 0x18}, {0x19, 0x16}, {0x1A, 0x1C}, {0x1B, 0xC7},
    {0x1C, 0x00}, {0x1D, 0xB2}, {0x23, 0xE9}, {0x24, 0x2A}, {0x25, 0x00},
    {0x26, 0x1F}, {0x29, 0x59}, {0x2C, 0x81}, {0x2D, 0x35}, {0x2E, 0x09},
    {0x07, 0x04}, {0x09, 0x00}, {0x06, 0x00},
};
constexpr int kOokRegCount = static_cast<int>(sizeof(kOokRegs) / sizeof(kOokRegs[0]));

uint8_t s_ccVersion = 0;

// Hard SPI recovery. A CC1101 that stops driving SO has been seen to survive
// both an SRES strobe and an ESP32 reset in this firmware (2026-12-13): the
// module only came back after its supply was cycled. Before giving up we add a
// software attempt that is harmless when the chip is healthy: drive ~80 clocks
// with CS held low (no command header, so the chip cannot act on it), raise CS,
// wait, then let the normal SRES bring-up run again. If that also fails the
// module really is unpowered/latched and the operator has to power-cycle.
void ccSpiKick() {
  pinMode(kCcCs, OUTPUT);
  digitalWrite(kCcCs, LOW);
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  for (int i = 0; i < 10; ++i) SPI.transfer(0xFF);
  SPI.endTransaction();
  digitalWrite(kCcCs, HIGH);
  delay(2);
}

void radioBusBegin() {
  // Keep the microSD mounted: an SD.end()/SD.begin() cycle per capture broke the
  // second auto-save on the shared HSPI (esp_vfs_fat_register 0x101, measured
  // 2026-12-06). CC1101 frames are SPI transactions with CS5 asserted, so the
  // card (CS10 high) is inert while the radio is active.
  holdSdInactiveOnSharedSpi();
  pinMode(kCcCs, OUTPUT);
  digitalWrite(kCcCs, HIGH);
  delay(2);
}

void radioIdle() {
  ccStrobe(0x36, kTimeoutFastMs);  // SIDLE
  pinMode(kGdo0, INPUT);
}

enum class St : uint8_t { Busy, Ok, Fail };

// Bring-up retry budget. A CC1101 that stops driving SO (MISO stays high) was
// observed once after a capture session; only a board power cycle cleared it.
// Re-running SRES from a clean CS usually revives a latched SPI state, so the
// bring-up retries twice before it reports the fault and tells the operator to
// power-cycle instead of leaving the radio silently dead.
uint8_t s_bringRetry = 0;
constexpr uint8_t kBringRetries = 2;

// Staged CC1101 bring-up so no single tick() call sleeps the console for 30+ ms.
// stage 0 = SRES, 1 = VERSION check + config, 2 = frequency/modulation/PA,
// 3 = wait for SCAL (2 ms).
St radioBringUp(uint8_t& stage, bool tx, uint32_t& tPhase, char* lineOut,
                size_t lineN) {
  switch (stage) {
    case 0:
      radioBusBegin();
      ccStrobe(0x30);  // SRES
      tPhase = millis();
      stage = 1;
      return St::Busy;
    case 1: {
      if (millis() - tPhase < 35) return St::Busy;
      uint8_t ver = 0;
      if (!ccReadStatus(0x31, &ver)) {
        if (s_bringRetry < kBringRetries) {
          ++s_bringRetry;
          if (s_bringRetry == 1) ccSpiKick();  // clock-out recovery before SRES
          stage = 0;  // clean CS + SRES again, then re-check VERSION
          return St::Busy;
        }
        snprintf(lineOut, lineN,
                 "CC1101 NO RESPONSE (miso timeout) after %u tries - power-cycle "
                 "the board if it persists",
                 static_cast<unsigned>(kBringRetries + 1));
        return St::Fail;
      }
      s_bringRetry = 0;
      s_ccVersion = ver;
      for (int i = 0; i < kOokRegCount; ++i) {
        if (kOokRegs[i][0] == 0x1A) continue;  // AGCCTRL2 applied below (bench override)
        if (!ccWriteReg(kOokRegs[i][0], kOokRegs[i][1])) {
          snprintf(lineOut, lineN, "CC1101 REG WRITE FAIL");
          return St::Fail;
        }
      }
      if (!ccWriteReg(0x1A, s_agc2)) {  // AGCCTRL2: DEM_DCFILT_OFF? no - RX gain target
        snprintf(lineOut, lineN, "CC1101 AGC WRITE FAIL");
        return St::Fail;
      }
      stage = 2;
      return St::Busy;
    }
    case 2: {
      const uint32_t f = static_cast<uint32_t>(s_freqMhz * 65536.0f / 26.0f) & 0xFFFFFFu;
      uint8_t de = 12, dm = 34, be = 2, bm = 0, ve = 4, vm = 7;
      rateToRegs(s_profile.rateKbps, de, dm);
      bwToRegs(s_profile.bwKhz, be, bm);
      devToRegs(s_profile.devKhz, ve, vm);
      const uint8_t mdmcfg4 = static_cast<uint8_t>((be << 6) | (bm << 4) | (de & 0x0F));
      const uint8_t mdmcfg2 = static_cast<uint8_t>(modBits(s_profile.mod) | (s_profile.useSync ? 0x03 : 0x00));
      const uint8_t dev = static_cast<uint8_t>((ve << 4) | (vm & 0x07));
      // FREND0 = 0x11 selects PATABLE[1] (PA power from the profile).
      const uint8_t pa[8] = {0x00, s_profile.pa, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
      const uint8_t iocfg0 = tx ? 0x0E : 0x0D;  // TX data in / RX async data out
      bool ok = ccWriteReg(0x0D, static_cast<uint8_t>((f >> 16) & 0xFF)) &&
                ccWriteReg(0x0E, static_cast<uint8_t>((f >> 8) & 0xFF)) &&
                ccWriteReg(0x0F, static_cast<uint8_t>(f & 0xFF)) &&
                ccWriteReg(0x10, mdmcfg4) &&
                ccWriteReg(0x11, dm) &&
                ccWriteReg(0x12, mdmcfg2) &&
                ccWriteReg(0x15, dev) &&
                ccWriteReg(0x1A, s_agc2) &&
                ccWriteReg(0x08, 0x32) &&  // PKTCTRL0: async serial, infinite length
                ccWriteReg(0x22, 0x11) &&  // FREND0: ASK PA table index 0
                ccWriteBurst(0x3E, pa, 8) &&
                ccWriteReg(0x02, iocfg0);
      if (ok && s_profile.useSync) {
        ok = ccWriteReg(0x04, static_cast<uint8_t>((s_profile.syncWord >> 8) & 0xFF)) &&
             ccWriteReg(0x05, static_cast<uint8_t>(s_profile.syncWord & 0xFF));
      }
      if (!ok) {
        snprintf(lineOut, lineN, "CC1101 CONFIG FAIL");
        return St::Fail;
      }
      ccStrobe(0x33);  // SCAL
      tPhase = millis();
      stage = 3;
      return St::Busy;
    }
    case 3:
      if (millis() - tPhase < 2) return St::Busy;
      return St::Ok;
  }
  return St::Fail;
}

// ── captured frames (split at idle gaps) ──────────────────────────────────
struct Frame {
  uint16_t start;
  uint16_t count;
};
Frame s_frames[kMaxFrames];
uint8_t s_frameCount = 0;

void buildFrames();
void setEdgesFromAlternatingLevels(uint16_t count, uint8_t firstLvl);

// Collapse sub-70 us glitches (ESD/edges of the OOK slicer) so the frame
// builder sees the modulation, not noise. Two adjacent short segments are
// merged into the previous one.
void filterGlitches() {
  const uint16_t n = s_edgeCount;
  if (n < 3) return;
  uint16_t out = 0;
  for (uint16_t i = 0; i < n; ++i) {
    uint16_t d = edgeDur(i);
    if (d < kMinEdgeUs) {
      if (i + 1 < n) {
        d = static_cast<uint16_t>(d + edgeDur(i + 1));
        ++i;
        if (out) {
          const uint32_t sum = static_cast<uint32_t>(edgeDur(out - 1)) + d;
          s_edgeUs[out - 1] = static_cast<uint16_t>(sum > 65535u ? 65535u : sum);
        }
        continue;
      }
      break;
    }
    if (out != i) {
      s_edgeUs[out] = d;
      const uint8_t lvl = edgeLvl(i);
      if (lvl) s_edgeLvl[out >> 3] = static_cast<uint8_t>(s_edgeLvl[out >> 3] | (1u << (out & 7)));
      else s_edgeLvl[out >> 3] = static_cast<uint8_t>(s_edgeLvl[out >> 3] & ~(1u << (out & 7)));
    }
    ++out;
  }
  s_edgeCount = out;
}

// Keep only the longest plausible frame: a real OOK frame has >=10 edges and
// dominates noise bursts. Without this the 4096-edge buffer fills with noise
// and replay transmits the noise (measured 2026-12-06: 27 bogus frames).
void keepBestFrame() {
  buildFrames();
  int best = -1;
  uint16_t bestCount = 0;
  for (int i = 0; i < s_frameCount; ++i) {
    const uint16_t c = s_frames[i].count;
    if (c > bestCount) { bestCount = c; best = i; }
  }
  if (best < 0 || bestCount < 10) return;
  const uint16_t start = s_frames[best].start;
  const uint16_t count = s_frames[best].count;
  const uint8_t firstLvl = edgeLvl(start);
  for (uint16_t i = 0; i < count; ++i) s_edgeUs[i] = s_edgeUs[start + i];
  setEdgesFromAlternatingLevels(count, firstLvl);
  s_edgeCount = count;
  buildFrames();
}

void buildFrames() {
  s_frameCount = 0;
  const uint16_t n = s_edgeCount;
  uint16_t i = 0;
  while (i < n && s_frameCount < kMaxFrames) {
    const uint16_t start = i;
    while (i < n) {
      const uint16_t d = edgeDur(i);
      ++i;
      if (d >= kIdleGapUs) break;  // the idle entry terminates this frame
    }
    if (i - start < 2) continue;  // isolated idle/noise entry: no waveform
    s_frames[s_frameCount].start = start;
    s_frames[s_frameCount].count = static_cast<uint16_t>(i - start);
    ++s_frameCount;
  }
}

// Decoded EV1527 code of the last capture (0 when the waveform did not decode).
uint32_t s_code = 0;
uint8_t s_codeBits = 0;
bool s_codeValid = false;
// Flipper Sub-GHz protocol decode of the last capture (33 static OOK protocols
// from the vendored GPL-3.0 library; see lib/flipper_subghz/README.md).
bool s_flipperValid = false;
divf_signal_t s_flipper = {};
int s_flipperMatches = 0;

void appendEdge(uint8_t lvl, uint16_t us) {
  const uint16_t k = s_edgeCount;
  if (k >= kMaxEdges) return;
  s_edgeUs[k] = us;
  if (lvl) s_edgeLvl[k >> 3] = static_cast<uint8_t>(s_edgeLvl[k >> 3] | (1u << (k & 7)));
  else s_edgeLvl[k >> 3] = static_cast<uint8_t>(s_edgeLvl[k >> 3] & ~(1u << (k & 7)));
  s_edgeCount = static_cast<uint16_t>(k + 1);
}

// Decode the captured OOK frame as EV1527 (portable, host-tested in
// test/host/div_ev1527_test.cpp).
bool decodeEv1527() {
  uint32_t code = 0;
  auto dur = [](uint16_t i) { return edgeDur(i); };
  auto lvl = [](uint16_t i) { return edgeLvl(i); };
  if (!divev::decode(s_edgeCount, dur, lvl, &code)) return false;
  // This module family transmits 23 payload bits plus a mandatory 1 end bit
  // (measured 2026-12-13: codes 0x555503/0x555509/0x555501 go out as
  // 0x555502/0x555508/0x555500, i.e. the LSB is always cleared on air), and its
  // receiver only accepts frames whose end bit is 1. Normalise to the module's
  // odd-code convention so a capture can be replayed to a C3/remote unchanged.
  code |= 1u;
  s_code = code;
  s_codeBits = 24;
  s_codeValid = true;
  return true;
}

// Regenerate the decoded code with textbook EV1527 timings instead of replaying
// the captured edges (jitter/long gaps from the capture may confuse the receiver).
void synthEv1527() {
  if (!s_codeValid || s_codeBits != 24) return;
  uint16_t k = 0;
  auto put = [&](uint8_t lvl, uint16_t us) {
    if (k >= kMaxEdges) return;
    s_edgeUs[k] = us;
    if (lvl) s_edgeLvl[k >> 3] = static_cast<uint8_t>(s_edgeLvl[k >> 3] | (1u << (k & 7)));
    else s_edgeLvl[k >> 3] = static_cast<uint8_t>(s_edgeLvl[k >> 3] & ~(1u << (k & 7)));
    ++k;
  };
  put(1, 380);
  put(0, 9800);
  for (int b = 23; b >= 0; --b) {
    const bool one = ((s_code >> b) & 1u) != 0;
    put(1, one ? 1140 : 380);
    put(0, one ? 380 : 1140);
  }
  s_edgeCount = k;
  s_frameCount = 1;
  s_frames[0].start = 0;
  s_frames[0].count = k;
}

// Flipper decoder feed context: the stored edges plus the segment that was
// still open when capture stopped (the ISR stores only segments that ended).
struct FlipFeedCtx {
  uint16_t stored;
  uint16_t openDur;
  uint8_t openLvl;
  uint8_t repeat;
  bool addGuardLow;
};

uint16_t flipDurAt(size_t i, void* c) {
  const FlipFeedCtx* x = static_cast<const FlipFeedCtx*>(c);
  const size_t total = static_cast<size_t>(x->stored) * x->repeat;
  if (i < total) return edgeDur(static_cast<uint16_t>(i % x->stored));
  if (i == total) return x->openDur;
  return 100000;
}

uint8_t flipLvlAt(size_t i, void* c) {
  const FlipFeedCtx* x = static_cast<const FlipFeedCtx*>(c);
  const size_t total = static_cast<size_t>(x->stored) * x->repeat;
  if (i < total) return edgeLvl(static_cast<uint16_t>(i % x->stored));
  if (i == total) return x->openLvl;
  return 0;
}

const char* flipperPresetName() {
  // Flipper OOK presets select the RX filter bandwidth; match the runtime
  // profile rather than always claiming OOK650.
  return s_profile.bwKhz >= 400.0f ? "AM650" : "AM270";
}

// Run the Flipper decoder registry over the glitch-filtered capture. Flipper
// decoders confirm a frame by repetition/guard, so they need the open segment
// and (if the line ended high) one trailing low to complete the last frame.
void decodeFlipperCapture(uint8_t repeat = 1) {
  s_flipperValid = false;
  memset(&s_flipper, 0, sizeof s_flipper);
  s_flipperMatches = 0;
  const uint16_t stored = s_edgeCount;
  if (!stored) return;
  if (repeat < 1) repeat = 1;
  uint32_t elapsed = micros() - s_edgeLastUs;
  if (elapsed == 0) elapsed = 1;
  FlipFeedCtx ctx;
  ctx.stored = stored;
  ctx.openDur = static_cast<uint16_t>(elapsed > 65535UL ? 65535UL : elapsed);
  ctx.openLvl = s_segLvl ? 1 : 0;
  ctx.repeat = repeat;
  ctx.addGuardLow = ctx.openLvl != 0;
  const size_t total = static_cast<size_t>(stored) * repeat + 1 + (ctx.addGuardLow ? 1 : 0);
  if (divf_decode_iter(flipDurAt, flipLvlAt, &ctx, total, s_freqHz, flipperPresetName(),
                       &s_flipper, &s_flipperMatches)) {
    s_flipperValid = true;
  }
}

void edgeSink(uint16_t dur, uint8_t lvl, void*) { appendEdge(lvl, dur); }

// Rebuild one frame from the decoded protocol/key using Flipper's own encoder.
bool synthFlipper() {
  if (!s_flipperValid || !s_flipper.sub_text[0]) return false;
  const char* before = s_flipper.sub_text;
  s_edgeCount = 0;
  memset(const_cast<uint8_t*>(s_edgeLvl), 0, sizeof s_edgeLvl);
  char err[48] = "";
  size_t n = 0;
  if (!divf_encode_key_cb(before, kMaxEdges, edgeSink, nullptr, &n, err, sizeof err)) {
    Serial.printf("[sg] flipper encode fail: %s\n", err);
    return false;
  }
  if (n == 0) return false;
  s_edgeCount = static_cast<uint16_t>(n);
  s_frameCount = 1;
  s_frames[0].start = 0;
  s_frames[0].count = static_cast<uint16_t>(n);
  return true;
}

void setEdgesFromAlternatingLevels(uint16_t count, uint8_t firstLvl) {
  memset(const_cast<uint8_t*>(s_edgeLvl), 0, sizeof s_edgeLvl);
  uint8_t lvl = firstLvl ? 1 : 0;
  for (uint16_t i = 0; i < count; ++i) {
    if (lvl) s_edgeLvl[i >> 3] = static_cast<uint8_t>(s_edgeLvl[i >> 3] | (1u << (i & 7)));
    lvl ^= 1u;
  }
}

void waitUs(uint32_t us) {
  // Precision matters for the pulses (<3 ms); long captured idle gaps use delay()
  // so the WiFi/HTTP tasks keep running instead of a multi-ms busy loop.
  if (us >= 3000) {
    delay(us / 1000);
    const uint32_t rem = us % 1000;
    if (rem) delayMicroseconds(rem);
  } else {
    delayMicroseconds(us);
  }
}

// Defined with the chunked profile I/O below; armJob() clears it up front.
void ioReset();

const divcore::ParamVal* findParam(const divcore::CmdIn& c, const char* k);

void applyFreqParam(const divcore::CmdIn& c) {
  const divcore::ParamVal* fp = findParam(c, "freq");
  if (!fp || !fp->is_num) return;
  const uint32_t hz = static_cast<uint32_t>(fp->num * 1000000.0 + 0.5);
  // CC1101 bands: 300-348 (covers the 315 family), 387-464 (433 family) and
  // 779-928 (868/915 family). Frequencies in the synthesizer gaps are rejected.
  if ((hz >= 300000000UL && hz <= 500000000UL) ||
      (hz >= 779000000UL && hz <= 928000000UL)) {
    s_freqHz = hz;
    s_freqMhz = static_cast<float>(hz) / 1000000.0f;
  }
}

const divcore::ParamVal* findParam(const divcore::CmdIn& c, const char* k) {
  for (int i = 0; i < c.nparams; ++i)
    if (strcmp(c.params[i].k, k) == 0) return &c.params[i];
  return nullptr;
}

// ── service state ─────────────────────────────────────────────────────────
enum class Job : uint8_t {
  None,
  Capture,
  Replay,
  ListSaved,
  FileReplay,
  DeleteSaved,
  JamStart,
  JammerStart,
  BruteStart,
};

Job g_job = Job::None;
uint8_t s_stage = 0;
uint8_t s_radioStage = 0;
uint32_t s_tPhase = 0;
uint32_t s_jobStartMs = 0;
uint32_t s_captureStartMs = 0;
char g_jobTool[24] = "";
char g_jobAction[16] = "";
uint32_t g_jobCseq = 0;
char s_owner[24] = "";
bool s_groupHeld = false;

// status enums are exactly the descriptor enums (contract §5.3.1)
const char* s_replayState = "idle";  // idle|capturing|ready|replaying|error
const char* s_savedState = "idle";   // idle|listing|ready|error
int16_t s_lastRssi = 0;
uint16_t s_repeat = 3;
char s_fileName[36] = "";
char s_saveName[36] = "";

// replay cursor
uint8_t s_rep = 0;
uint8_t s_frameIdx = 0;
uint16_t s_entryIdx = 0;
uint16_t s_entryRemUs = 0;
bool s_replayChunked = false;

// jam detector
bool s_jamRunning = false;
uint32_t s_jamCseq = 0;
uint32_t s_jamStartMs = 0;
uint32_t s_jamLastSampleMs = 0;
uint32_t s_jamLastEventMs = 0;
int16_t s_jamRssi = 0;
uint16_t s_jamDuty = 0;
uint8_t s_jamWin[kJamWindow] = {0};
uint8_t s_jamIdx = 0;
uint8_t s_jamCount = 0;

// subghz.jammer / subghz.brute sessions (ported upstream ESP32-DIV features).
constexpr uint32_t kJammerSessionMs = 30000;
constexpr uint32_t kJammerSweepMs = 1000;
constexpr uint32_t kBruteSessionMs = 60000;
constexpr uint32_t kBruteBudgetUs = 4000;
constexpr uint32_t kStatusEventMs = 500;
constexpr uint8_t kJammerModeCont = 0;
constexpr uint8_t kJammerModeNoise = 1;

bool s_jammerRunning = false;
uint32_t s_jammerCseq = 0;
uint32_t s_jammerStartMs = 0;
uint32_t s_jammerLastSweepMs = 0;
uint32_t s_jammerLastEventMs = 0;
uint8_t s_jammerMode = kJammerModeCont;
bool s_jammerAuto = false;
uint8_t s_jammerFreqIdx = 11;  // 433.92 MHz in divbrute::kFreqsHz

bool s_bruteRunning = false;
uint32_t s_bruteCseq = 0;
uint32_t s_bruteStartMs = 0;
uint32_t s_bruteLastEventMs = 0;
bool s_bruteDebruijn = true;
uint8_t s_bruteBits = 12;
uint16_t s_brutePulseUs = 350;
uint8_t s_bruteProtocol = 1;
uint32_t s_bruteState = 1;
uint32_t s_bruteIndex = 0;
uint32_t s_bruteTotal = 0;
RCSwitch s_bruteSwitch;

bool holdGroup(const char* tool) {
  if (!divrt::acquire(divrt::GRP_SPI, tool)) return false;
  snprintf(s_owner, sizeof s_owner, "%s", tool);
  s_groupHeld = true;
  return true;
}

void releaseGroup() {
  if (!s_groupHeld) return;
  divrt::release(s_owner);
  s_groupHeld = false;
}

void clearJob() {
  g_job = Job::None;
  s_bringRetry = 0;
  s_stage = 0;
  s_radioStage = 0;
}

void armJob(Job j, const divcore::CmdIn& c) {
  g_job = j;
  s_stage = 0;
  s_radioStage = 0;
  ioReset();
  s_tPhase = 0;
  g_jobCseq = c.cseq;
  s_jobStartMs = millis();
  snprintf(g_jobTool, sizeof g_jobTool, "%s", c.tool);
  snprintf(g_jobAction, sizeof g_jobAction, "%s", c.action);
}

// Terminal event for the action that just finished. `ok` + code + line + data.
// keepGroup is used by subghz.jam_detect: its `start` completes while the radio
// session (and therefore GRP_SPI) must stay held until stop/timeout.
void finishJob(bool ok, uint16_t code, const char* line, const char* data,
               bool keepGroup = false) {
  divrt::emitDone(g_jobTool, g_jobAction, g_jobCseq, ok ? 1 : 0, code, line, data,
                  millis() - s_jobStartMs);
  clearJob();
  if (!keepGroup) releaseGroup();
}

// Append to a JSON buffer built with snprintf; keeps the optional decode fields
// (legacy code vs Flipper protocol) from turning into nested ternaries.
void jcat(char* buf, size_t cap, const char* fmt, ...) {
  const size_t len = strlen(buf);
  if (len >= cap) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf + len, cap - len, fmt, ap);
  va_end(ap);
}

void appendFlipperJson(char* buf, size_t cap) {
  if (!s_flipperValid) return;
  jcat(buf, cap, ",\"proto\":\"%s\",\"key\":\"%016llX\",\"fbits\":%u",
       s_flipper.protocol, static_cast<unsigned long long>(s_flipper.key),
       static_cast<unsigned>(s_flipper.bits));
}

// ── profile file I/O (only called from tick()) ────────────────────────────
bool validProfileName(const char* s) {
  if (!s) return false;
  const size_t n = strlen(s);
  if (n < 5 || n > 32) return false;
  if (strchr(s, '/') || strstr(s, "..")) return false;
  const bool isBin = strcmp(s + n - 4, ".bin") == 0;
  const bool isSub = strcmp(s + n - 4, ".sub") == 0;
  if (!isBin && !isSub) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = s[i];
    if (c < 0x20 || c > 0x7e) return false;
  }
  return true;
}

void buildProfilePath(char* out, size_t n, const char* name) {
  snprintf(out, n, "%s/%s", kSubDir, name);
}

// ── chunked profile I/O ───────────────────────────────────────────────────
// The card only mounts reliably at 1 MHz on this unit (patch 0003), so touching a
// whole 8 KB profile in one go would block divrt::tick() for tens of ms. Both
// directions therefore move one small block per tick and keep no File handle open
// between ticks (another service may legitimately remount SD in between).
constexpr uint16_t kIoEdgesPerTick = 128;  // 256 B per open/append/close

struct ProfileIo {
  char path[48];
  uint16_t total;    // edge slots to transfer
  uint16_t done;     // edge slots transferred so far
  uint32_t offset0;  // byte offset of the first duration
  uint8_t firstLvl;  // DIVSG1 flags bit0 / 1 for the bare fallback
  bool header;       // true when the first block also carries the header (save)
  bool fromSub;      // loaded from a Flipper .sub (edges already parsed)
  char err[32];
};

ProfileIo s_io{};

void ioReset() {
  memset(&s_io, 0, sizeof s_io);
  s_io.firstLvl = 1;
}

bool ioBeginSave(const char* name, char* errLine, size_t errN) {
  ioReset();
  if (!divrt::sdPresent()) { snprintf(errLine, errN, "no sd"); return false; }
  // Mounting is the one inherently blocking step (~100 ms worst case); it happens
  // once per action, before any data is moved.
  if (sdio::ensureDir(kSubDir) != sdio::E_OK) {
    snprintf(errLine, errN, "sd mount failed");
    return false;
  }
  snprintf(s_io.path, sizeof s_io.path, "%s/%s", kSubDir, name);
  const uint16_t count = s_edgeCount;
  uint8_t hdr[kHdrSize];
  memset(hdr, 0, sizeof hdr);
  memcpy(hdr, kMagic, sizeof kMagic);
  hdr[6] = 1;
  hdr[7] = count ? edgeLvl(0) : 0;
  hdr[8] = static_cast<uint8_t>(count & 0xFF);
  hdr[9] = static_cast<uint8_t>((count >> 8) & 0xFF);
  hdr[10] = static_cast<uint8_t>(s_freqHz & 0xFF);
  hdr[11] = static_cast<uint8_t>((s_freqHz >> 8) & 0xFF);
  hdr[12] = static_cast<uint8_t>((s_freqHz >> 16) & 0xFF);
  hdr[13] = static_cast<uint8_t>((s_freqHz >> 24) & 0xFF);
  File f = SD.open(s_io.path, FILE_WRITE);
  if (!f) { snprintf(errLine, errN, "open failed"); return false; }
  const bool ok = (f.write(hdr, sizeof hdr) == sizeof hdr);
  f.close();
  if (!ok) {
    snprintf(errLine, errN, "write failed");
    SD.remove(s_io.path);
    return false;
  }
  s_io.total = count;
  s_io.done = 0;
  return true;
}

// Load a Flipper .sub (Key or RAW) into the capture buffers. Flipper .sub files
// are small; 12 KB covers a Key file and a few hundred RAW edges. The SD read is
// bounded and runs from tick(); the file handle is closed before parsing.
bool loadSubFromPath(const char* name, char* errLine, size_t errN) {
  if (!divrt::sdPresent()) { snprintf(errLine, errN, "sd absent"); return false; }
  if (sdio::ensureDir(kSubDir) != sdio::E_OK) {
    snprintf(errLine, errN, "sd mount failed");
    return false;
  }
  char path[48];
  buildProfilePath(path, sizeof path, name);
  const size_t cap = 12288;
  char* buf = static_cast<char*>(malloc(cap));
  if (!buf) { snprintf(errLine, errN, "oom"); return false; }
  size_t n = 0;
  const sdio::Err e = sdio::readFile(path, buf, cap - 1, &n);
  if (e != sdio::E_OK) {
    free(buf);
    snprintf(errLine, errN, "%s",
             e == sdio::E_TOOBIG ? "sub too big" : sdio::errName(e));
    return false;
  }
  buf[n] = '\0';
  s_edgeCount = 0;
  memset(const_cast<uint8_t*>(s_edgeLvl), 0, sizeof s_edgeLvl);
  s_codeValid = false;
  s_code = 0;
  s_codeBits = 0;
  s_flipperValid = false;
  s_flipperMatches = 0;
  memset(&s_flipper, 0, sizeof s_flipper);
  divf_signal_t sig;
  char kind[8] = "";
  char err[40] = "";
  uint32_t freq = 0;
  size_t ec = 0;
  const bool ok = divf_load_sub_cb(buf, kind, sizeof kind, &sig, kMaxEdges, edgeSink,
                                   nullptr, &ec, &freq, err, sizeof err);
  free(buf);
  if (!ok) {
    s_edgeCount = 0;
    snprintf(errLine, errN, "bad sub: %s", err);
    return false;
  }
  if (ec == 0 || s_edgeCount == 0) {
    s_edgeCount = 0;
    snprintf(errLine, errN, "empty sub");
    return false;
  }
  s_freqHz = freq;
  s_freqMhz = static_cast<float>(freq) / 1000000.0f;
  s_edgeLastUs = micros();
  s_segLvl = 0;
  s_flipper = sig;
  s_flipperValid = (strcmp(kind, "KEY") == 0);
  s_frameCount = 1;
  s_frames[0].start = 0;
  s_frames[0].count = s_edgeCount;
  return true;
}

// Returns 1 = more to do, 0 = finished, -1 = failed (see s_io.err).
int ioPumpSave() {
  if (s_io.done >= s_io.total) return 0;
  uint16_t chunk = static_cast<uint16_t>(s_io.total - s_io.done);
  if (chunk > kIoEdgesPerTick) chunk = kIoEdgesPerTick;
  uint8_t blk[2 * kIoEdgesPerTick];
  for (uint16_t i = 0; i < chunk; ++i) {
    const uint16_t d = edgeDur(static_cast<uint16_t>(s_io.done + i));
    blk[i * 2] = static_cast<uint8_t>(d & 0xFF);
    blk[i * 2 + 1] = static_cast<uint8_t>((d >> 8) & 0xFF);
  }
  File f = SD.open(s_io.path, FILE_APPEND);
  if (!f) { snprintf(s_io.err, sizeof s_io.err, "append failed"); return -1; }
  const size_t want = static_cast<size_t>(chunk) * 2;
  const bool ok = (f.write(blk, want) == want);
  f.close();
  if (!ok) { snprintf(s_io.err, sizeof s_io.err, "write failed"); return -1; }
  s_io.done = static_cast<uint16_t>(s_io.done + chunk);
  return (s_io.done >= s_io.total) ? 0 : 1;
}

// Parse the header and set up the chunked load. Returns false with errLine set.
bool ioBeginLoad(const char* name, char* errLine, size_t errN) {
  ioReset();
  snprintf(s_io.path, sizeof s_io.path, "%s/%s", kSubDir, name);
  if (!divrt::sdPresent()) { snprintf(errLine, errN, "sd absent"); return false; }
  if (sdio::ensureDir(kSubDir) != sdio::E_OK) {
    snprintf(errLine, errN, "sd mount failed");
    return false;
  }
  const size_t nameLen = strlen(name);
  if (nameLen > 4 && strcmp(name + nameLen - 4, ".sub") == 0) {
    if (!loadSubFromPath(name, errLine, errN)) return false;
    s_io.fromSub = true;
    s_io.total = 0;
    s_io.done = 0;
    return true;
  }
  File f = SD.open(s_io.path, FILE_READ);
  if (!f) { snprintf(errLine, errN, "no file"); return false; }
  const size_t fsize = static_cast<size_t>(f.size());
  uint8_t hdr[kHdrSize];
  bool haveHdr = false;
  if (fsize >= kHdrSize && f.read(hdr, kHdrSize) == kHdrSize) {
    haveHdr = (memcmp(hdr, kMagic, sizeof kMagic) == 0) && hdr[6] == 1;
  }
  f.close();

  uint16_t count = 0;
  uint32_t offset0 = kHdrSize;
  uint8_t firstLvl = 1;
  uint32_t fileHz = kOokDefaultHz;
  if (haveHdr) {
    fileHz = static_cast<uint32_t>(hdr[10]) | (static_cast<uint32_t>(hdr[11]) << 8) |
             (static_cast<uint32_t>(hdr[12]) << 16) | (static_cast<uint32_t>(hdr[13]) << 24);
    if (!((fileHz >= 300000000UL && fileHz <= 500000000UL) ||
          (fileHz >= 779000000UL && fileHz <= 928000000UL)))
      fileHz = kOokDefaultHz;
    count = static_cast<uint16_t>(hdr[8] | (hdr[9] << 8));
    firstLvl = static_cast<uint8_t>(hdr[7] & 1u);
    if (count == 0 || count > kMaxEdges ||
        fsize != kHdrSize + static_cast<size_t>(count) * 2) {
      snprintf(errLine, errN, "bad header");
      return false;
    }
  } else {
    // Documented fallback: bare u16 LE durations, first level assumed HIGH.
    if (fsize < 4 || (fsize % 2) != 0 || fsize > kMaxEdges * 2) {
      snprintf(errLine, errN, "no compatible file");
      return false;
    }
    count = static_cast<uint16_t>(fsize / 2);
    offset0 = 0;
  }
  s_freqHz = fileHz;
  s_freqMhz = static_cast<float>(fileHz) / 1000000.0f;
  s_io.total = count;
  s_io.offset0 = offset0;
  s_io.firstLvl = firstLvl;
  return true;
}

// Returns 1 = more to do, 0 = finished, -1 = failed.
int ioPumpLoad() {
  if (s_io.done >= s_io.total) return 0;
  uint16_t chunk = static_cast<uint16_t>(s_io.total - s_io.done);
  if (chunk > kIoEdgesPerTick) chunk = kIoEdgesPerTick;
  File f = SD.open(s_io.path, FILE_READ);
  if (!f) { snprintf(s_io.err, sizeof s_io.err, "open failed"); return -1; }
  const uint32_t off = s_io.offset0 + static_cast<uint32_t>(s_io.done) * 2u;
  uint8_t blk[2 * kIoEdgesPerTick];
  bool ok = f.seek(off);
  const size_t want = static_cast<size_t>(chunk) * 2;
  if (ok) ok = (f.read(blk, want) == want);
  f.close();
  if (!ok) { snprintf(s_io.err, sizeof s_io.err, "read failed"); return -1; }
  for (uint16_t i = 0; i < chunk; ++i) {
    s_edgeUs[s_io.done + i] = static_cast<uint16_t>(blk[i * 2] | (blk[i * 2 + 1] << 8));
  }
  s_io.done = static_cast<uint16_t>(s_io.done + chunk);
  return (s_io.done >= s_io.total) ? 0 : 1;
}

// ── replay ────────────────────────────────────────────────────────────────
void replayStartCursor() {
  s_rep = 0;
  s_frameIdx = 0;
  s_entryIdx = 0;
  s_entryRemUs = 0;
  s_replayChunked = false;
}

// One tick of bit-banging: play whole entries until the per-tick signal budget is
// used up, then hold the current level and continue in the next tick. Returns true
// when every repetition has been sent.
bool replayStep() {
  const uint32_t t0 = micros();
  for (;;) {
    if (s_frameIdx >= s_frameCount) {
      s_frameIdx = 0;
      s_entryIdx = 0;
      s_entryRemUs = 0;
      if (++s_rep >= s_repeat) {
        digitalWrite(kGdo0, LOW);
        return true;
      }
      continue;
    }
    const Frame& f = s_frames[s_frameIdx];
    if (s_entryIdx < f.start) s_entryIdx = f.start;
    const uint16_t end = static_cast<uint16_t>(f.start + f.count);
    if (s_entryIdx >= end) {
      ++s_frameIdx;
      s_entryIdx = 0;
      s_entryRemUs = 0;
      continue;
    }
    const uint16_t d = s_entryRemUs ? s_entryRemUs : edgeDur(s_entryIdx);
    const uint32_t used = micros() - t0;
    if (used + d > kReplayChunkUs) {
      if (used >= kReplayChunkUs) {
        s_replayChunked = true;  // already out of budget: resume next tick
        return false;
      }
      if (!s_entryRemUs) digitalWrite(kGdo0, edgeLvl(s_entryIdx));
      const uint32_t w = kReplayChunkUs - used;
      const uint16_t wait = static_cast<uint16_t>(w > d ? d : w);
      waitUs(wait);
      s_entryRemUs = static_cast<uint16_t>(d - wait);
      s_replayChunked = true;
      return false;
    }
    if (!s_entryRemUs) digitalWrite(kGdo0, edgeLvl(s_entryIdx));
    waitUs(d);
    s_entryRemUs = 0;
    ++s_entryIdx;
  }
}

// Replay-side radio bring-up. Keeps its progress in s_radioStage so the job
// phase counter (s_stage) stays independent. Returns true once STX is issued and
// the 2 ms settle has elapsed; on failure the job is finished and false returned.
bool replayRadio(uint32_t now) {
  if (s_radioStage <= 3) {
    char errLine[48];
    const St st = radioBringUp(s_radioStage, true, s_tPhase, errLine, sizeof errLine);
    if (st == St::Fail) {
      s_replayState = "error";
      s_fileName[0] = '\0';
      finishJob(false, divcore::HW_FAULT, errLine, "{\"pulses\":0}");
      return false;
    }
    if (st == St::Busy) return false;
    s_radioStage = 10;
    return false;
  }
  if (s_radioStage == 10) {
    pinMode(kGdo0, OUTPUT);
    digitalWrite(kGdo0, LOW);
    ccStrobe(0x35);  // STX
    s_tPhase = millis();
    s_radioStage = 11;
    return false;
  }
  if (s_radioStage == 11) {
    if (now - s_tPhase < 2) return false;
    s_radioStage = 12;
  }
  return true;
}

// ── jam detector ──────────────────────────────────────────────────────────
void jamReset() {
  memset(s_jamWin, 0, sizeof s_jamWin);
  s_jamIdx = 0;
  s_jamCount = 0;
  s_jamDuty = 0;
  s_jamRssi = 0;
}

void jamSample(uint32_t now) {
  if (now - s_jamLastSampleMs < kJamPeriodMs) return;
  s_jamLastSampleMs = now;
  s_jamRssi = ccRssiDbm();
  const uint8_t above = (s_jamRssi > kJamFloorDbm) ? 1 : 0;
  s_jamWin[s_jamIdx] = above;  // oldest slot is overwritten once the window is full
  if (s_jamCount < kJamWindow) ++s_jamCount;
  s_jamIdx = static_cast<uint8_t>((s_jamIdx + 1) % kJamWindow);
  uint16_t hits = 0;
  for (int i = 0; i < s_jamCount; ++i) hits = static_cast<uint16_t>(hits + s_jamWin[i]);
  s_jamDuty = s_jamCount ? static_cast<uint16_t>(hits * 100u / s_jamCount) : 0;

  if (now - s_jamLastEventMs >= kJamEventMs) {
    s_jamLastEventMs = now;
    char line[121];
    char data[96];
    snprintf(line, sizeof line, "RX jam rssi=%d duty=%u%%", s_jamRssi, s_jamDuty);
    snprintf(data, sizeof data, "{\"rssi\":%d,\"duty\":%u}", s_jamRssi, s_jamDuty);
    divrt::emit("rx", "subghz.jam_detect", "start", s_jamCseq, 1, 0, line, data);
  }
}

// End the jam session. The terminal event belongs to the running `start` action
// (its stored cseq), so a client waiting on that cseq sees the session end.
void jamStop(const char* why) {
  radioIdle();
  s_jamRunning = false;
  clearJob();  // a stop during JamStart's bring-up must not keep configuring
  char line[121];
  char data[96];
  snprintf(line, sizeof line, "OK jam_detect stopped (%s)", why);
  snprintf(data, sizeof data, "{\"state\":\"idle\",\"duty\":%u}", s_jamDuty);
  divrt::emitDone("subghz.jam_detect", "start", s_jamCseq, 1, divcore::OK, line, data,
                  millis() - s_jamStartMs);
  releaseGroup();
}

// Retune an already-configured async-serial TX path without a full bring-up.
void jammerRetune() {
  const uint32_t f = static_cast<uint32_t>(s_freqMhz * 65536.0f / 26.0f) & 0xFFFFFFu;
  ccStrobe(0x36, kTimeoutFastMs);  // SIDLE
  ccWriteReg(0x0D, static_cast<uint8_t>((f >> 16) & 0xFF));
  ccWriteReg(0x0E, static_cast<uint8_t>((f >> 8) & 0xFF));
  ccWriteReg(0x0F, static_cast<uint8_t>(f & 0xFF));
  ccStrobe(0x35, kTimeoutFastMs);  // STX
}

void jammerStop(const char* why) {
  digitalWrite(kGdo0, LOW);
  radioIdle();
  s_jammerRunning = false;
  clearJob();
  char line[121];
  char data[160];
  snprintf(line, sizeof line, "OK jammer stopped (%s)", why);
  snprintf(data, sizeof data,
           "{\"state\":\"idle\",\"freq_hz\":%lu,\"mode\":\"%s\",\"auto\":%u}",
           static_cast<unsigned long>(s_freqHz),
           s_jammerMode == kJammerModeNoise ? "noise" : "cont", s_jammerAuto ? 1u : 0u);
  divrt::emitDone("subghz.jammer", "start", s_jammerCseq, 1, divcore::OK, line, data,
                  millis() - s_jammerStartMs);
  releaseGroup();
}

void bruteStop(const char* why, bool done) {
  digitalWrite(kGdo0, LOW);
  if (!s_bruteDebruijn) s_bruteSwitch.disableTransmit();
  radioIdle();
  s_bruteRunning = false;
  clearJob();
  char line[121];
  char data[200];
  snprintf(line, sizeof line, "OK brute %s (%s)", done ? "done" : "stopped", why);
  snprintf(data, sizeof data,
           "{\"state\":\"idle\",\"index\":%lu,\"total\":%lu,\"mode\":\"%s\",\"bits\":%u}",
           static_cast<unsigned long>(s_bruteIndex),
           static_cast<unsigned long>(s_bruteTotal),
           s_bruteDebruijn ? "debruijn" : "brute", static_cast<unsigned>(s_bruteBits));
  divrt::emitDone("subghz.brute", "start", s_bruteCseq, 1, divcore::OK, line, data,
                  millis() - s_bruteStartMs);
  releaseGroup();
}

void jammerSessionTick(uint32_t now) {
  if (now - s_jammerStartMs >= kJammerSessionMs) {
    jammerStop("30s limit");
    return;
  }
  if (s_jammerAuto && now - s_jammerLastSweepMs >= kJammerSweepMs) {
    s_jammerLastSweepMs = now;
    s_jammerFreqIdx =
        static_cast<uint8_t>((s_jammerFreqIdx + 1) % divbrute::kFreqCount);
    s_freqHz = divbrute::kFreqsHz[s_jammerFreqIdx];
    s_freqMhz = static_cast<float>(s_freqHz) / 1000000.0f;
    jammerRetune();
  }
  if (s_jammerMode == kJammerModeNoise) {
    // Bounded noise burst per tick; the upstream feature wrote random bytes to
    // the TX FIFO, this async-serial path randomises the GDO0 level instead.
    const uint32_t t0 = micros();
    while (micros() - t0 < 3500) {
      digitalWrite(kGdo0, random(2) ? HIGH : LOW);
      delayMicroseconds(50);
    }
  } else {
    digitalWrite(kGdo0, HIGH);
  }
  divrt::setTool("subghz.jammer", "running", 0, 0, now - s_jammerStartMs);
  if (now - s_jammerLastEventMs >= kStatusEventMs) {
    s_jammerLastEventMs = now;
    char line[121];
    char data[128];
    snprintf(line, sizeof line, "TX jammer %s %.3fMHz%s",
             s_jammerMode == kJammerModeNoise ? "noise" : "cont", s_freqMhz,
             s_jammerAuto ? " auto" : "");
    snprintf(data, sizeof data, "{\"freq_hz\":%lu,\"mode\":\"%s\",\"auto\":%u}",
             static_cast<unsigned long>(s_freqHz),
             s_jammerMode == kJammerModeNoise ? "noise" : "cont",
             s_jammerAuto ? 1u : 0u);
    divrt::emit("tx", "subghz.jammer", "start", s_jammerCseq, 1, 0, line, data);
  }
}

void bruteSessionTick(uint32_t now) {
  if (now - s_bruteStartMs >= kBruteSessionMs) {
    bruteStop("60s limit", false);
    return;
  }
  if (s_bruteDebruijn) {
    const uint32_t pulse = s_brutePulseUs;
    uint32_t steps = kBruteBudgetUs / pulse;
    if (steps < 1) steps = 1;
    for (uint32_t i = 0; i < steps && s_bruteIndex < s_bruteTotal; ++i) {
      const uint8_t bit = static_cast<uint8_t>(s_bruteState & 1u);
      digitalWrite(kGdo0, bit ? HIGH : LOW);
      delayMicroseconds(pulse);
      const uint32_t fb = divbrute::lfsrFeedback(s_bruteBits, s_bruteState);
      s_bruteState = ((s_bruteState << 1) | fb) & divbrute::lfsrMask(s_bruteBits);
      ++s_bruteIndex;
    }
    if (s_bruteIndex >= s_bruteTotal) {
      bruteStop("done", true);
      return;
    }
  } else {
    if (s_bruteIndex >= s_bruteTotal) {
      bruteStop("done", true);
      return;
    }
    // RCSwitch::send blocks for one frame; keep it to one code per tick so a
    // stop/other command is observed between codes (upstream used a while-loop).
    s_bruteSwitch.send(s_bruteIndex, s_bruteBits);
    ++s_bruteIndex;
    if (s_bruteIndex >= s_bruteTotal) {
      bruteStop("done", true);
      return;
    }
  }
  const uint32_t pct =
      s_bruteTotal
          ? static_cast<uint32_t>((static_cast<uint64_t>(s_bruteIndex) * 100u) /
                                  s_bruteTotal)
          : 0;
  divrt::setTool("subghz.brute", "running", 0,
                 pct > 100 ? 100 : static_cast<uint16_t>(pct), now - s_bruteStartMs);
  if (now - s_bruteLastEventMs >= kStatusEventMs) {
    s_bruteLastEventMs = now;
    char line[128];
    char data[160];
    snprintf(line, sizeof line, "TX brute %s index=%lu/%lu",
             s_bruteDebruijn ? "debruijn" : "brute",
             static_cast<unsigned long>(s_bruteIndex),
             static_cast<unsigned long>(s_bruteTotal));
    snprintf(data, sizeof data,
             "{\"index\":%lu,\"total\":%lu,\"mode\":\"%s\",\"bits\":%u}",
             static_cast<unsigned long>(s_bruteIndex),
             static_cast<unsigned long>(s_bruteTotal),
             s_bruteDebruijn ? "debruijn" : "brute",
             static_cast<unsigned>(s_bruteBits));
    divrt::emit("tx", "subghz.brute", "start", s_bruteCseq, 1, 0, line, data);
  }
}

// ── stop (handled before the busy gate, contract §3.9) ────────────────────
uint16_t handleStop(const divcore::CmdIn& c) {
  char line[121];

  if (strcmp(c.tool, "subghz.jam_detect") == 0) {
    if (s_jamRunning) {
      jamStop("client stop");
    } else {
      snprintf(line, sizeof line, "OK stop (idle)");
      divrt::emitDone("subghz.jam_detect", c.action, c.cseq, 1, divcore::OK, line,
                      "{\"state\":\"idle\"}", 0);
    }
    return divcore::OK;
  }

  if (strcmp(c.tool, "subghz.jammer") == 0) {
    if (s_jammerRunning) {
      jammerStop("client stop");
    } else {
      snprintf(line, sizeof line, "OK stop (idle)");
      divrt::emitDone("subghz.jammer", c.action, c.cseq, 1, divcore::OK, line,
                      "{\"state\":\"idle\"}", 0);
    }
    return divcore::OK;
  }

  if (strcmp(c.tool, "subghz.brute") == 0) {
    if (s_bruteRunning) {
      bruteStop("client stop", false);
    } else {
      snprintf(line, sizeof line, "OK stop (idle)");
      divrt::emitDone("subghz.brute", c.action, c.cseq, 1, divcore::OK, line,
                      "{\"state\":\"idle\"}", 0);
    }
    return divcore::OK;
  }

  // subghz.replay (subghz.saved declares no stop action)
  if (g_job == Job::Capture) {
    detachInterrupt(digitalPinToInterrupt(kGdo0));
    radioIdle();
    if (s_stage >= 4 && s_io.path[0]) SD.remove(s_io.path);  // drop partial file
    // A manual stop must run the same post-processing as the automatic end,
    // otherwise the caller holds a raw glitchy buffer: no decode, no frame
    // trimming, and a replay that the receiver cannot read (measured
    // 2026-12-13: every externally-stopped capture replayed as noise).
    s_lastRssi = ccRssiDbm();
    filterGlitches();
    decodeFlipperCapture();
    keepBestFrame();
    decodeEv1527();
    buildFrames();
    s_replayState = (s_edgeCount && s_frameCount) ? "ready" : "idle";
    const bool decodedAny = s_codeValid || s_flipperValid;
    snprintf(line, sizeof line, "OK capture stopped pulses=%u frames=%u%s", s_edgeCount,
             static_cast<unsigned>(s_frameCount), decodedAny ? " decoded" : "");
    char data[256];
    snprintf(data, sizeof data,
             "{\"stopped\":1,\"pulses\":%u,\"frames\":%u,\"rssi\":%d,\"decoded\":%u",
             s_edgeCount, static_cast<unsigned>(s_frameCount), s_lastRssi,
             decodedAny ? 1u : 0u);
    if (s_codeValid) {
      jcat(data, sizeof data, ",\"code\":%06lX,\"bits\":%u",
           static_cast<unsigned long>(s_code), static_cast<unsigned>(s_codeBits));
    }
    appendFlipperJson(data, sizeof data);
    jcat(data, sizeof data, "}");
    finishJob(true, divcore::OK, line, data);
    return divcore::OK;
  }
  if (g_job == Job::Replay || g_job == Job::FileReplay) {
    digitalWrite(kGdo0, LOW);
    radioIdle();
    s_replayState = "ready";
    snprintf(line, sizeof line, "OK replay stopped pulses=%u", s_edgeCount);
    char data[96];
    snprintf(data, sizeof data, "{\"stopped\":1,\"pulses\":%u}", s_edgeCount);
    finishJob(true, divcore::OK, line, data);
    return divcore::OK;
  }
  snprintf(line, sizeof line, "OK stop (idle)");
  divrt::emitDone("subghz.replay", c.action, c.cseq, 1, divcore::OK, line,
                  "{\"stopped\":1}", 0);
  return divcore::OK;
}

// ── dispatch / tick / status ──────────────────────────────────────────────
bool owns_(const char* tool) { return strncmp(tool, "subghz.", 7) == 0; }

void begin_() {}

SubghzInfo g_info{};

uint16_t dispatch_(const divcore::CmdIn& c, char* why, size_t whyN,
                   const char** busyGroup) {
  // STOP first: div_services.cpp lets stop=1 bypass the group gate, and stop must
  // terminate a running session instead of being rejected as BUSY.
  if (strcmp(c.action, "stop") == 0) return handleStop(c);

  if (g_job != Job::None || s_jamRunning || s_jammerRunning || s_bruteRunning) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    if (why && whyN) snprintf(why, whyN, "subghz busy");
    return divcore::BUSY;
  }

  // subghz.jammer / subghz.brute: service sessions that reuse the upstream
  // ESP32-DIV feature facts/algorithms (div_brute.h + RCSwitch for framed codes).
  if (strcmp(c.tool, "subghz.jammer") == 0 || strcmp(c.tool, "subghz.brute") == 0) {
    if (strcmp(c.action, "start") != 0) {
      if (why && whyN) snprintf(why, whyN, "action");
      return divcore::UNSUPPORTED;
    }
    if (strcmp(c.tool, "subghz.jammer") == 0) {
      uint8_t mode = kJammerModeCont;
      const divcore::ParamVal* mp = findParam(c, "mode");
      if (mp) {
        if (!mp->is_str) {
          if (why && whyN) snprintf(why, whyN, "param:mode");
          return divcore::BAD_PARAM;
        }
        if (strcmp(mp->s, "noise") == 0) mode = kJammerModeNoise;
        else if (strcmp(mp->s, "cont") != 0) {
          if (why && whyN) snprintf(why, whyN, "param:mode");
          return divcore::BAD_PARAM;
        }
      }
      bool autoSweep = false;
      const divcore::ParamVal* sp = findParam(c, "sweep");
      if (sp) {
        if (!sp->is_str) {
          if (why && whyN) snprintf(why, whyN, "param:sweep");
          return divcore::BAD_PARAM;
        }
        if (strcmp(sp->s, "auto") == 0) autoSweep = true;
        else if (strcmp(sp->s, "off") != 0) {
          if (why && whyN) snprintf(why, whyN, "param:sweep");
          return divcore::BAD_PARAM;
        }
      }
      if (!holdGroup(c.tool)) {
        if (busyGroup) *busyGroup = divrt::heldNames();
        return divcore::BUSY;
      }
      applyFreqParam(c);
      if (autoSweep) {
        s_jammerFreqIdx = 0;
        s_freqHz = divbrute::kFreqsHz[0];
        s_freqMhz = static_cast<float>(s_freqHz) / 1000000.0f;
      }
      s_jammerMode = mode;
      s_jammerAuto = autoSweep;
      s_jammerCseq = c.cseq;
      s_jammerStartMs = millis();
      s_jammerLastSweepMs = millis();
      s_jammerLastEventMs = millis();
      s_jammerRunning = true;
      armJob(Job::JammerStart, c);
      divrt::setTool(c.tool, "running", 0, 0, 0);
      return divcore::OK;
    }

    // subghz.brute
    bool debruijn = true;
    const divcore::ParamVal* mp = findParam(c, "mode");
    if (mp) {
      if (!mp->is_str) {
        if (why && whyN) snprintf(why, whyN, "param:mode");
        return divcore::BAD_PARAM;
      }
      if (strcmp(mp->s, "brute") == 0) debruijn = false;
      else if (strcmp(mp->s, "debruijn") != 0) {
        if (why && whyN) snprintf(why, whyN, "param:mode");
        return divcore::BAD_PARAM;
      }
    }
    uint8_t bits = 12;
    const divcore::ParamVal* bp = findParam(c, "bits");
    if (bp) {
      const int v = bp->is_num ? static_cast<int>(bp->num + 0.5)
                               : (bp->is_str ? atoi(bp->s) : -1);
      bool ok = false;
      for (int i = 0; i < divbrute::kBitsChoiceCount; ++i)
        if (divbrute::kBitsChoices[i] == v) ok = true;
      if (!ok) {
        if (why && whyN) snprintf(why, whyN, "param:bits");
        return divcore::BAD_PARAM;
      }
      bits = static_cast<uint8_t>(v);
    }
    uint16_t pulse = 350;
    const divcore::ParamVal* pp = findParam(c, "pulse");
    if (pp) {
      const int v = pp->is_num ? static_cast<int>(pp->num + 0.5)
                               : (pp->is_str ? atoi(pp->s) : -1);
      bool ok = false;
      for (int i = 0; i < divbrute::kPulseChoiceCount; ++i)
        if (divbrute::kPulseChoicesUs[i] == v) ok = true;
      if (!ok) {
        if (why && whyN) snprintf(why, whyN, "param:pulse");
        return divcore::BAD_PARAM;
      }
      pulse = static_cast<uint16_t>(v);
    }
    uint8_t proto = 1;
    const divcore::ParamVal* rp = findParam(c, "protocol");
    if (rp) {
      const int v = rp->is_num ? static_cast<int>(rp->num + 0.5)
                               : (rp->is_str ? atoi(rp->s) : -1);
      if (v < 1 || v > 12) {
        if (why && whyN) snprintf(why, whyN, "param:protocol");
        return divcore::BAD_PARAM;
      }
      proto = static_cast<uint8_t>(v);
    }
    if (!holdGroup(c.tool)) {
      if (busyGroup) *busyGroup = divrt::heldNames();
      return divcore::BUSY;
    }
    applyFreqParam(c);
    s_bruteDebruijn = debruijn;
    s_bruteBits = bits;
    s_brutePulseUs = pulse;
    s_bruteProtocol = proto;
    s_bruteState = 1;
    s_bruteIndex = 0;
    s_bruteTotal =
        debruijn ? divbrute::debruijnTotal(bits)
                 : (bits >= 31 ? 0x7FFFFFFFu : (1UL << bits));
    s_bruteCseq = c.cseq;
    s_bruteStartMs = millis();
    s_bruteLastEventMs = millis();
    s_bruteRunning = true;
    armJob(Job::BruteStart, c);
    divrt::setTool(c.tool, "running", 0, 0, 0);
    return divcore::OK;
  }

  if (strcmp(c.tool, "subghz.replay") == 0) {
    if (!holdGroup(c.tool)) {
      if (busyGroup) *busyGroup = divrt::heldNames();
      return divcore::BUSY;
    }
    if (strcmp(c.action, "capture") == 0) {
      applyFreqParam(c);
      s_replayState = "capturing";
      armJob(Job::Capture, c);
      divrt::setTool(c.tool, "running", 0, 0, 0);
      return divcore::OK;
    }
    if (strcmp(c.action, "replay") == 0) {
      if (s_edgeCount == 0) {
        releaseGroup();
        if (why && whyN) snprintf(why, whyN, "no capture");
        return divcore::BAD_PARAM;
      }
      applyFreqParam(c);
      s_repeat = 3;
      const divcore::ParamVal* rp = findParam(c, "repeat");
      if (rp && rp->is_num) {
        const int v = static_cast<int>(rp->num);
        if (v >= 1 && v <= 10) s_repeat = static_cast<uint16_t>(v);
      }
      // Prefer the existing EV1527 synthesis for module-compatible captures
      // (its LSB normalisation is a YS-RF34DL convention); other protocols are
      // regenerated with Flipper's own encoder.
      if (s_codeValid && !s_rawReplay) synthEv1527();
      else if (s_flipperValid && !s_rawReplay && synthFlipper()) {
        // frames set by synthFlipper
      } else {
        buildFrames();
      }
      if (s_frameCount == 0) {
        releaseGroup();
        if (why && whyN) snprintf(why, whyN, "no frame");
        return divcore::BAD_PARAM;
      }
      // Restart the bit cursor. Only the file replay path did this, so a RAM
      // replay inherited the previous run's cursor: the second replay after a
      // boot transmitted nothing (or only a tail), which looks like "the C3
      // cannot hear the DIV" (measured 2026-12-13).
      replayStartCursor();
      s_fileName[0] = '\0';
      s_replayState = "replaying";
      armJob(Job::Replay, c);
      divrt::setTool(c.tool, "running", 1, 0, 0);
      return divcore::OK;
    }
    releaseGroup();
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }

  if (strcmp(c.tool, "subghz.saved") == 0) {
    if (strcmp(c.action, "list") == 0) {
      s_savedState = "listing";
      armJob(Job::ListSaved, c);
      return divcore::OK;
    }
    const divcore::ParamVal* p = findParam(c, "profile");
    if (!p || !p->is_str || !validProfileName(p->s)) {
      if (why && whyN) snprintf(why, whyN, "param:profile");
      return divcore::BAD_PARAM;
    }
    snprintf(s_fileName, sizeof s_fileName, "%s", p->s);
    if (strcmp(c.action, "replay") == 0) {
      if (!holdGroup(c.tool)) {
        s_fileName[0] = '\0';
        if (busyGroup) *busyGroup = divrt::heldNames();
        return divcore::BUSY;
      }
      s_replayState = "replaying";
      armJob(Job::FileReplay, c);
      divrt::setTool(c.tool, "running", 1, 0, 0);
      return divcore::OK;
    }
    if (strcmp(c.action, "delete") == 0) {
      armJob(Job::DeleteSaved, c);
      return divcore::OK;
    }
    s_fileName[0] = '\0';
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }

  if (strcmp(c.tool, "subghz.jam_detect") == 0) {
    if (strcmp(c.action, "start") != 0) {
      if (why && whyN) snprintf(why, whyN, "action");
      return divcore::UNSUPPORTED;
    }
    if (!holdGroup(c.tool)) {
      if (busyGroup) *busyGroup = divrt::heldNames();
      return divcore::BUSY;
    }
    jamReset();
    s_jamRunning = true;
    s_jamCseq = c.cseq;
    s_jamStartMs = millis();
    s_jamLastSampleMs = 0;
    s_jamLastEventMs = 0;
    armJob(Job::JamStart, c);
    divrt::setTool(c.tool, "running", 0, 0, 0);
    return divcore::OK;
  }

  if (why && whyN) snprintf(why, whyN, "tool");
  return divcore::UNSUPPORTED;
}

void tick_(uint32_t now) {
  // A running jam session keeps ticking after its `start` action completed.
  if (s_jamRunning && g_job == Job::None) {
    if (now - s_jamStartMs >= kJamSessionMs) {
      jamStop("30s limit");
      return;
    }
    jamSample(now);
    return;
  }
  if (s_jammerRunning && g_job == Job::None) {
    jammerSessionTick(now);
    return;
  }
  if (s_bruteRunning && g_job == Job::None) {
    bruteSessionTick(now);
    return;
  }
  if (g_job == Job::None) return;

  char errLine[48] = "";

  switch (g_job) {
    // ── subghz.replay capture ────────────────────────────────────────────
    case Job::Capture: {
      switch (s_stage) {
        case 0: {  // CC1101 OOK bring-up (RX)
          const St st = radioBringUp(s_radioStage, false, s_tPhase, errLine, sizeof errLine);
          if (st == St::Fail) {
            s_replayState = "error";
            finishJob(false, divcore::HW_FAULT, errLine, "{\"pulses\":0}");
            return;
          }
          if (st == St::Busy) return;
          s_radioStage = 10;
          s_stage = 1;
          return;
        }
        case 1:
          pinMode(kGdo0, INPUT);
          ccStrobe(0x34);  // SRX
          s_tPhase = millis();
          s_stage = 2;
          return;
        case 2:
          if (millis() - s_tPhase < 5) return;
          s_edgeCount = 0;
          s_codeValid = false;
          s_code = 0;
          s_flipperValid = false;
          s_flipperMatches = 0;
          memset(&s_flipper, 0, sizeof s_flipper);
          memset(const_cast<uint8_t*>(s_edgeLvl), 0, sizeof s_edgeLvl);
          s_edgeLastUs = micros();
          s_segLvl = digitalRead(kGdo0) ? 1 : 0;
          attachInterrupt(digitalPinToInterrupt(kGdo0), gdo0EdgeIsr, CHANGE);
          s_captureStartMs = millis();
          s_replayState = "capturing";
          s_stage = 3;
          return;
        case 3: {
          const uint16_t edges = s_edgeCount;
          const bool full = (edges >= kMaxEdges);
          const bool timedOut = (millis() - s_captureStartMs >= kCaptureMaxMs);
          // End as soon as a real burst is over instead of recording 10 s of noise.
          // Do not stop early on ambient clicks: a remote frame is >=40 edges and
          // the capture must be armed long enough for SEND (~0.8 s) to finish.
          const bool quiet = (edges >= 40 && millis() - s_captureStartMs > 2500 &&
                              micros() - s_edgeLastUs > kStopIdleUs);
          divrt::setTool("subghz.replay", "running", 0,
                         static_cast<uint16_t>((edges * 100u) / kMaxEdges),
                         millis() - s_jobStartMs);
          if (!full && !timedOut && !quiet) return;
          detachInterrupt(digitalPinToInterrupt(kGdo0));
          radioIdle();
          s_lastRssi = ccRssiDbm();
          filterGlitches();
          decodeFlipperCapture();
          keepBestFrame();
          decodeEv1527();
          s_replayState = (s_edgeCount && s_frameCount) ? "ready" : "error";
          snprintf(s_saveName, sizeof s_saveName, "cap_%lu.bin",
                   static_cast<unsigned long>(millis()));
          s_stage = 4;
          return;
        }
        case 4: {  // create + header (the SD mount happens here, once)
          if (s_noSave) {
            // Bench mode: the SD mount costs seconds and makes scripted
            // capture/replay loops time out. Keep the capture in RAM only.
            s_replayState = "ready";
            char line[121];
            char data[256];
            const bool decodedAny = s_codeValid || s_flipperValid;
            snprintf(line, sizeof line, "OK capture pulses=%u frames=%u decoded=%u (no save)",
                     s_edgeCount, static_cast<unsigned>(s_frameCount),
                     decodedAny ? 1u : 0u);
            snprintf(data, sizeof data,
                     "{\"pulses\":%u,\"freq_hz\":%lu,\"rssi\":%d,\"frames\":%u,"
                     "\"decoded\":%u,\"saved\":0",
                     s_edgeCount, static_cast<unsigned long>(s_freqHz), s_lastRssi,
                     static_cast<unsigned>(s_frameCount), decodedAny ? 1u : 0u);
            if (s_codeValid) {
              jcat(data, sizeof data, ",\"code\":\"%06lX\",\"bits\":%u",
                   static_cast<unsigned long>(s_code),
                   static_cast<unsigned>(s_codeBits));
            }
            appendFlipperJson(data, sizeof data);
            jcat(data, sizeof data, "}");
            finishJob(true, divcore::OK, line, data);
            return;
          }
          char why[40] = "";
          if (!ioBeginSave(s_saveName, why, sizeof why)) {
            // The radio capture itself succeeded; only the auto-save side effect
            // failed. Report done with saved:0 instead of pretending the capture
            // failed, and keep the RAM capture replayable.
            s_replayState = "ready";
            char line[121];
            char data[110];
            snprintf(line, sizeof line, "OK capture pulses=%u (save failed: %s)",
                     s_edgeCount, why);
            snprintf(data, sizeof data,
                     "{\"pulses\":%u,\"freq_hz\":%lu,\"rssi\":%d,\"frames\":%u,"
                     "\"saved\":0}",
                     s_edgeCount, static_cast<unsigned long>(s_freqHz), s_lastRssi,
                     static_cast<unsigned>(s_frameCount));
            finishJob(true, divcore::OK, line, data);
            return;
          }
          s_stage = 5;
          return;
        }
        case 5: {
          const int r = ioPumpSave();
          if (r < 0) {
            SD.remove(s_io.path);  // never leave a half-written profile behind
            s_replayState = "ready";
            char line[121];
            char data[110];
            snprintf(line, sizeof line, "OK capture pulses=%u (save failed: %s)",
                     s_edgeCount, s_io.err);
            snprintf(data, sizeof data,
                     "{\"pulses\":%u,\"freq_hz\":%lu,\"rssi\":%d,\"frames\":%u,"
                     "\"saved\":0}",
                     s_edgeCount, static_cast<unsigned long>(s_freqHz), s_lastRssi,
                     static_cast<unsigned>(s_frameCount));
            finishJob(true, divcore::OK, line, data);
            return;
          }
          if (r > 0) return;
          s_replayState = "ready";
          s_stage = 6;
          return;
        }
        case 6: {
          const uint16_t edges = s_edgeCount;
          char line[140];
          char data[280];
          char subName[40] = "";
          // Persist the decoded code next to the raw capture (cap_NNN.txt): the
          // .bin keeps the waveform, the sidecar makes the code visible without
          // re-decoding (and survives a reboot).
          if (s_codeValid) {
            char path[48];
            snprintf(path, sizeof path, "%s/%s", kSubDir, s_saveName);
            char* dot = strrchr(path, '.');
            if (dot) snprintf(dot, 4, ".txt");
            char note[128];
            const int n = snprintf(note, sizeof note,
                                   "code=%06lX bits=%u freq=%.3fMHz pulses=%u rssi=%d\n",
                                   static_cast<unsigned long>(s_code),
                                   static_cast<unsigned>(s_codeBits), s_freqMhz, edges,
                                   s_lastRssi);
            if (n > 0) {
              // The SD is already mounted by the capture save that just finished;
              // write directly instead of sdio::ready() (which may remount).
              File f = SD.open(path, FILE_WRITE);
              if (f) {
                f.write(reinterpret_cast<const uint8_t*>(note), static_cast<size_t>(n));
                f.close();
              }
            }
          }
          // Flipper .sub Key sidecar: the same decode as the .bin waveform in
          // the format Flipper itself loads. Written only after the decoder
          // produced a serialized Key file (non-RAW static protocol).
          if (s_flipperValid && s_flipper.sub_text[0]) {
            snprintf(subName, sizeof subName, "%s", s_saveName);
            char* dot = strrchr(subName, '.');
            if (dot) snprintf(dot, 4, ".sub");
            char spath[48];
            snprintf(spath, sizeof spath, "%s/%s", kSubDir, subName);
            File f = SD.open(spath, FILE_WRITE);
            const size_t sz = strlen(s_flipper.sub_text);
            const bool ok = f && f.write(reinterpret_cast<const uint8_t*>(s_flipper.sub_text),
                                         sz) == sz;
            if (f) f.close();
            if (!ok) subName[0] = '\0';
          }
          const bool decodedAny = s_codeValid || s_flipperValid;
          if (s_codeValid) {
            snprintf(line, sizeof line,
                     "OK capture pulses=%u frames=%u code=%06lX saved=%s", edges,
                     static_cast<unsigned>(s_frameCount),
                     static_cast<unsigned long>(s_code), s_saveName);
          } else if (s_flipperValid) {
            snprintf(line, sizeof line,
                     "OK capture pulses=%u frames=%u proto=%s saved=%s", edges,
                     static_cast<unsigned>(s_frameCount), s_flipper.protocol, s_saveName);
          } else {
            snprintf(line, sizeof line, "OK capture pulses=%u frames=%u saved=%s", edges,
                     static_cast<unsigned>(s_frameCount), s_saveName);
          }
          snprintf(data, sizeof data,
                   "{\"pulses\":%u,\"freq_hz\":%lu,\"rssi\":%d,\"frames\":%u,"
                   "\"decoded\":%u,\"saved\":1,\"file\":\"%s\"",
                   edges, static_cast<unsigned long>(s_freqHz), s_lastRssi,
                   static_cast<unsigned>(s_frameCount), decodedAny ? 1u : 0u, s_saveName);
          if (s_codeValid) {
            jcat(data, sizeof data, ",\"code\":\"%06lX\",\"bits\":%u",
                 static_cast<unsigned long>(s_code), static_cast<unsigned>(s_codeBits));
          }
          appendFlipperJson(data, sizeof data);
          if (subName[0]) jcat(data, sizeof data, ",\"sub\":\"%s\"", subName);
          jcat(data, sizeof data, "}");
          finishJob(true, divcore::OK, line, data);
          return;
        }
        default:
          finishJob(false, divcore::HW_FAULT, "capture state error", "{\"pulses\":0}");
          return;
      }
    }

    // ── subghz.replay replay (RAM capture) ───────────────────────────────
    case Job::Replay: {
      if (!replayRadio(now)) return;
      // armJob() resets s_stage to 0; once the radio is ready advance to the
      // bit-bang stage. Without this the job stayed "running" forever (measured
      // 2026-12-06: stop needed after 37 s).
      if (s_stage == 0) s_stage = 10;
      if (s_stage == 10) {
        if (!replayStep()) return;
        s_stage = 11;
        s_tPhase = millis();
        return;
      }
      if (s_stage == 11) {
        if (millis() - s_tPhase < 10) return;
        radioIdle();
        char line[121];
        char data[190];
        snprintf(line, sizeof line, "OK replay pulses=%u freq=%.3f x%u%s", s_edgeCount,
                 s_freqMhz, static_cast<unsigned>(s_repeat), s_replayChunked ? " chunked" : "");
        snprintf(data, sizeof data,
                 "{\"pulses\":%u,\"freq_hz\":%lu,\"repeat\":%u,\"frames\":%u,"
                 "\"chunked\":%u}",
                 s_edgeCount, static_cast<unsigned long>(s_freqHz),
                 static_cast<unsigned>(s_repeat), static_cast<unsigned>(s_frameCount),
                 s_replayChunked ? 1u : 0u);
        s_replayState = "ready";
        finishJob(true, divcore::OK, line, data);
        return;
      }
      return;
    }

    // ── subghz.saved replay ──────────────────────────────────────────────
    case Job::FileReplay: {
      switch (s_stage) {
        case 0: {
          char why[40] = "";
          if (!ioBeginLoad(s_fileName, why, sizeof why)) {
            s_replayState = "error";
            char line[121];
            snprintf(line, sizeof line, "LOAD FAIL %s", why);
            s_fileName[0] = '\0';
            finishJob(false, divcore::BAD_PARAM, line, "{\"pulses\":0}");
            return;
          }
          s_stage = 1;
          return;
        }
        case 1: {
          const int r = ioPumpLoad();
          if (r < 0) {
            s_replayState = "error";
            s_fileName[0] = '\0';
            finishJob(false, divcore::BAD_PARAM, s_io.err, "{\"pulses\":0}");
            return;
          }
          if (r > 0) return;
          if (s_io.fromSub) {
            // .sub loads already parsed the Key/RAW edges and set one frame.
            if (s_edgeCount == 0 || s_frameCount == 0) {
              s_replayState = "error";
              s_fileName[0] = '\0';
              finishJob(false, divcore::BAD_PARAM, "NO FRAME IN SUB", "{\"pulses\":0}");
              return;
            }
            s_repeat = 3;
            replayStartCursor();
            s_radioStage = 0;
            s_stage = 10;
            return;
          }
          setEdgesFromAlternatingLevels(s_io.total, s_io.firstLvl);
          buildFrames();
          if (s_frameCount == 0) {
            s_replayState = "error";
            s_fileName[0] = '\0';
            finishJob(false, divcore::BAD_PARAM, "NO FRAME IN FILE", "{\"pulses\":0}");
            return;
          }
          s_repeat = 3;
          replayStartCursor();
          s_radioStage = 0;
          s_stage = 10;
          return;
        }
        case 10:
          if (!replayRadio(now)) return;
          if (!replayStep()) return;
          s_stage = 11;
          s_tPhase = millis();
          return;
        case 11: {
          if (millis() - s_tPhase < 10) return;
          radioIdle();
          char line[121];
          char data[190];
          snprintf(line, sizeof line, "OK replay %s pulses=%u x%u%s", s_fileName, s_edgeCount,
                   static_cast<unsigned>(s_repeat), s_replayChunked ? " chunked" : "");
          snprintf(data, sizeof data,
                   "{\"pulses\":%u,\"freq_hz\":%lu,\"repeat\":%u,\"frames\":%u,"
                   "\"chunked\":%u,\"file\":\"%s\"}",
                   s_edgeCount, static_cast<unsigned long>(s_freqHz),
                   static_cast<unsigned>(s_repeat), static_cast<unsigned>(s_frameCount),
                   s_replayChunked ? 1u : 0u, s_fileName);
          s_replayState = "ready";
          s_fileName[0] = '\0';
          finishJob(true, divcore::OK, line, data);
          return;
        }
        default:
          s_fileName[0] = '\0';
          finishJob(false, divcore::HW_FAULT, "replay state error", "{\"pulses\":0}");
          return;
      }
    }

    // ── subghz.saved list / delete ───────────────────────────────────────
    case Job::ListSaved: {
      static const char* const kSavedSuffixes[] = {".bin", ".sub"};
      const int cnt = sdio::listAny(kSubDir, 32, kSavedSuffixes, 2);
      if (cnt < 0) {
        const sdio::Err e = sdio::lastErr();
        if (e == sdio::E_NOCARD) {
          s_savedState = "error";
          finishJob(false, divcore::HW_FAULT, "SD ABSENT", "{\"count\":0}");
        } else if (e == sdio::E_NODIR) {
          s_savedState = "idle";
          finishJob(true, divcore::OK, "OK /subghz empty (no dir)", "{\"count\":0}");
        } else {
          s_savedState = "error";
          finishJob(false, divcore::HW_FAULT, "SD LIST FAILED", "{\"count\":0}");
        }
        return;
      }
      s_savedState = cnt ? "ready" : "idle";
      char line[121];
      char data[64];
      snprintf(line, sizeof line, "OK /subghz files=%d", cnt);
      snprintf(data, sizeof data, "{\"count\":%d}", cnt);
      finishJob(true, divcore::OK, line, data);
      return;
    }

    case Job::DeleteSaved: {
      char path[48];
      buildProfilePath(path, sizeof path, s_fileName);
      const sdio::Err e = sdio::removeFile(path);
      char line[121];
      char data[96];
      if (e == sdio::E_OK) {
        snprintf(line, sizeof line, "OK delete %s", s_fileName);
        snprintf(data, sizeof data, "{\"deleted\":1,\"file\":\"%s\"}", s_fileName);
        s_fileName[0] = '\0';
        finishJob(true, divcore::OK, line, data);
        return;
      }
      snprintf(line, sizeof line, "DELETE FAIL %s (%s)", s_fileName, sdio::errName(e));
      s_fileName[0] = '\0';
      finishJob(false, divcore::BAD_PARAM, line, "{\"deleted\":0}");
      return;
    }

    // ── subghz.jam_detect start ──────────────────────────────────────────
    case Job::JamStart: {
      switch (s_stage) {
        case 0: {
          const St st = radioBringUp(s_radioStage, false, s_tPhase, errLine, sizeof errLine);
          if (st == St::Fail) {
            s_jamRunning = false;
            finishJob(false, divcore::HW_FAULT, errLine, "{\"state\":\"idle\"}");
            return;
          }
          if (st == St::Busy) return;
          s_radioStage = 10;
          s_stage = 1;
          return;
        }
        case 1:
          pinMode(kGdo0, INPUT);
          ccStrobe(0x34);  // SRX
          s_tPhase = millis();
          s_stage = 2;
          return;
        case 2:
          if (millis() - s_tPhase < 5) return;
          s_jamLastSampleMs = millis();
          s_jamLastEventMs = millis();
          s_jamStartMs = millis();
          // `start` completes here; the session keeps GRP_SPI (keepGroup=true) and
          // continues in the tick() branch above, ending with a terminal event on
          // this same action/cseq.
          finishJob(true, divcore::OK, "OK jam_detect running (30s)",
                    "{\"state\":\"running\"}", /*keepGroup=*/true);
          divrt::setTool("subghz.jam_detect", "running", 0, 0, 0);
          return;
        default:
          s_jamRunning = false;
          finishJob(false, divcore::HW_FAULT, "jam state error", "{\"state\":\"idle\"}");
          return;
      }
    }

    // ── subghz.jammer start ──────────────────────────────────────────────
    case Job::JammerStart: {
      switch (s_stage) {
        case 0: {
          const St st = radioBringUp(s_radioStage, true, s_tPhase, errLine, sizeof errLine);
          if (st == St::Fail) {
            s_jammerRunning = false;
            finishJob(false, divcore::HW_FAULT, errLine, "{\"state\":\"idle\"}");
            return;
          }
          if (st == St::Busy) return;
          s_radioStage = 10;
          pinMode(kGdo0, OUTPUT);
          digitalWrite(kGdo0, LOW);
          ccStrobe(0x35);  // STX
          s_tPhase = millis();
          s_stage = 1;
          return;
        }
        case 1:
          if (millis() - s_tPhase < 2) return;
          s_jammerLastSweepMs = millis();
          s_jammerLastEventMs = millis();
          if (s_jammerMode == kJammerModeCont) digitalWrite(kGdo0, HIGH);
          finishJob(true, divcore::OK, "OK jammer running (30s)",
                    "{\"state\":\"running\"}", /*keepGroup=*/true);
          divrt::setTool("subghz.jammer", "running", 0, 0, 0);
          return;
        default:
          s_jammerRunning = false;
          finishJob(false, divcore::HW_FAULT, "jammer state error",
                    "{\"state\":\"idle\"}");
          return;
      }
    }

    // ── subghz.brute start ───────────────────────────────────────────────
    case Job::BruteStart: {
      switch (s_stage) {
        case 0: {
          const St st = radioBringUp(s_radioStage, true, s_tPhase, errLine, sizeof errLine);
          if (st == St::Fail) {
            s_bruteRunning = false;
            finishJob(false, divcore::HW_FAULT, errLine, "{\"state\":\"idle\"}");
            return;
          }
          if (st == St::Busy) return;
          s_radioStage = 10;
          pinMode(kGdo0, OUTPUT);
          digitalWrite(kGdo0, LOW);
          ccStrobe(0x35);  // STX
          s_tPhase = millis();
          s_stage = 1;
          return;
        }
        case 1:
          if (millis() - s_tPhase < 2) return;
          if (!s_bruteDebruijn) {
            s_bruteSwitch.disableReceive();
            s_bruteSwitch.enableTransmit(kGdo0);
            s_bruteSwitch.setProtocol(s_bruteProtocol);
            s_bruteSwitch.setPulseLength(s_brutePulseUs);
            s_bruteSwitch.setRepeatTransmit(1);
          }
          s_bruteLastEventMs = millis();
          finishJob(true, divcore::OK, "OK brute running",
                    "{\"state\":\"running\"}", /*keepGroup=*/true);
          divrt::setTool("subghz.brute", "running", 0, 0, 0);
          return;
        default:
          s_bruteRunning = false;
          finishJob(false, divcore::HW_FAULT, "brute state error",
                    "{\"state\":\"idle\"}");
          return;
      }
    }

    default:
      clearJob();
      return;
  }
}

size_t status_(const char* tool, char* out, size_t n) {
  if (!n) return 0;
  divcore::Json j(out, n);
  if (strcmp(tool, "subghz.replay") == 0) {
    j.ch('{');
    j.key("state"); j.str(s_replayState);
    j.raw(",\"rssi\":"); j.num(s_lastRssi);
    j.raw(",\"pulses\":"); j.unum(static_cast<unsigned long long>(s_edgeCount));
    j.ch('}');
  } else if (strcmp(tool, "subghz.saved") == 0) {
    j.ch('{');
    j.key("state"); j.str(s_savedState);
    j.raw(",\"count\":"); j.unum(static_cast<unsigned long long>(sdRows()));
    j.ch('}');
  } else if (strcmp(tool, "subghz.jam_detect") == 0) {
    j.ch('{');
    j.key("state"); j.str(s_jamRunning ? "running" : "idle");
    j.raw(",\"rssi\":"); j.num(s_jamRssi);
    j.raw(",\"duty\":"); j.unum(static_cast<unsigned long long>(s_jamDuty));
    j.ch('}');
  } else if (strcmp(tool, "subghz.jammer") == 0) {
    j.ch('{');
    j.key("state"); j.str(s_jammerRunning ? "running" : "idle");
    j.raw(",\"freq\":"); j.unum(static_cast<unsigned long long>(s_freqHz / 1000));
    j.raw(",\"auto\":"); j.unum(s_jammerAuto ? 1u : 0u);
    j.raw(",\"noise\":"); j.unum(s_jammerMode == kJammerModeNoise ? 1u : 0u);
    j.ch('}');
  } else if (strcmp(tool, "subghz.brute") == 0) {
    j.ch('{');
    j.key("state"); j.str(s_bruteRunning ? "running" : "idle");
    j.raw(",\"mode\":"); j.str(s_bruteDebruijn ? "debruijn" : "brute");
    j.raw(",\"index\":"); j.unum(static_cast<unsigned long long>(s_bruteIndex));
    j.raw(",\"total\":"); j.unum(static_cast<unsigned long long>(s_bruteTotal));
    j.ch('}');
  } else {
    j.raw("{}");
  }
  j.size();
  return j.len;
}

}  // namespace

const Service kSubghzService = {"subghz", owns_, begin_, tick_, dispatch_, status_};

void subghzDebugProbe() {
  // Read-only: SRES would reset the chip, so this only parks CS and reads.
  pinMode(kCcCs, OUTPUT);
  digitalWrite(kCcCs, HIGH);
  holdSdInactiveOnSharedSpi();
  uint8_t ver = 0, part = 0, marc = 0, rssi = 0;
  // Status registers are read with the burst bit set (0xC0|x): VERSION 0x31 ->
  // 0xF1, PARTNUM 0x30 -> 0xF0. Reading them with the raw address writes the
  // register instead, which is how this probe first came back 0x5F/0xFF.
  const bool okVer = ccReadStatus(0x31, &ver, 50);
  const bool okPart = ccReadStatus(0x30, &part, 50);
  const bool okMarc = ccReadStatus(0x35, &marc, 50);
  const bool okRssi = ccReadStatus(0x34, &rssi, 50);
  Serial.printf("[sg] probe miso=%d ver=0x%02X partnum=0x%02X marcstate=0x%02X "
                "rssi_raw=%d rssi_dbm=%.1f job=%d edges=%u\n",
                (okVer && okPart && okMarc) ? 1 : 0, ver, part, marc,
                static_cast<int>(static_cast<int8_t>(rssi)),
                (static_cast<float>(static_cast<int8_t>(rssi)) / 2.0f) - 74.0f,
                static_cast<int>(g_job), static_cast<unsigned>(s_edgeCount));
}

void subghzSetNoSave(bool on) { s_noSave = on; }
void subghzSetAgc(uint8_t v) { s_agc2 = v; }
void subghzSetRawReplay(bool on) { s_rawReplay = on; }

void subghzDebugRssi(float mhz, float bwKhz) {
  // Tune, listen OOK, report the strongest RSSI over ~120 ms. Used to find the
  // real carrier of a transmitter (a sweep of 25 kHz steps answers "what
  // frequency is the C3 actually on?" without a spectrum analyser).
  if (!((mhz >= 300.0f && mhz <= 500.0f) ||
        (mhz >= 779.0f && mhz <= 928.0f))) {
    Serial.printf("[sg] rssi bad mhz=%.3f\n", mhz);
    return;
  }
  s_freqMhz = mhz;
  s_freqHz = static_cast<uint32_t>(mhz * 1000000.0f + 0.5f);
  char err[48] = "";
  uint8_t stage = 0;
  uint32_t tp = 0;
  for (int i = 0; i < 200; ++i) {
    const St st = radioBringUp(stage, false, tp, err, sizeof err);
    if (st == St::Ok) break;
    if (st == St::Fail) {
      Serial.printf("[sg] rssi fail %.3f: %s\n", mhz, err);
      return;
    }
    delay(1);
  }
  // radioBringUp only configures; the capture path starts RX with SRX too.
  // Without this the chip stays in IDLE and RSSI reads 0x80 (-128 dBm).
  // A narrow RX filter (~43 kHz when bwKhz is 0 / 43) makes the RSSI plateau
  // narrow enough to locate a carrier centre. Write MDMCFG4/MDMCFG3 (0x10/0x11)
  // - the earlier code wrote 0x1A (AGCCTRL2) here, so the filter never changed.
  {
    uint8_t be = 2, bm = 0;
    bwToRegs(bwKhz > 0.0f ? bwKhz : 43.0f, be, bm);
    uint8_t de = 12, dm = 34;
    rateToRegs(s_profile.rateKbps, de, dm);
    ccWriteReg(0x10, static_cast<uint8_t>((be << 6) | (bm << 4) | (de & 0x0F)));
    ccWriteReg(0x11, dm);
  }
  ccStrobe(0x34);  // SRX
  delay(3);
  int8_t best = -128;
  const uint32_t t0 = millis();
  while (millis() - t0 < 120) {
    uint8_t raw = 0;
    if (ccReadStatus(0x34, &raw)) {
      const int8_t v = static_cast<int8_t>(raw);
      if (v > best) best = v;
    }
    delay(3);
  }
  Serial.printf("[sg] rssi mhz=%.3f raw=%d dbm=%.1f\n", mhz, static_cast<int>(best),
                static_cast<float>(best) / 2.0f - 74.0f);
  radioIdle();
}

void subghzDebugKick() {
  ccSpiKick();
  uint8_t ver = 0;
  const bool ok = ccReadStatus(0x31, &ver, 50);
  Serial.printf("[sg] kick ok=%d ver=0x%02X\n", ok ? 1 : 0, ver);
}

void subghzDebugEdges() {
  Serial.printf("[sg] edges=%u frames=%u\n", s_edgeCount, static_cast<unsigned>(s_frameCount));
  const uint16_t n = s_edgeCount < 320 ? s_edgeCount : 320;
  for (uint16_t i = 0; i < n; ++i)
    Serial.printf("[sg] %u %c %u\n", i, edgeLvl(i) ? 'H' : 'L', edgeDur(i));
}

void subghzDebugFsub(const char* name) {
  while (name && *name == ' ') ++name;
  if (!name || !validProfileName(name)) {
    Serial.println("[sg] fsub bad name (.sub required)");
    return;
  }
  const size_t nlen = strlen(name);
  if (strcmp(name + nlen - 4, ".sub") != 0) {
    Serial.println("[sg] fsub bad name (.sub required)");
    return;
  }
  char buf[DIVF_SUB_TEXT_MAX + 8];
  const char* text = nullptr;
  if (s_flipperValid && divf_build_key_sub(&s_flipper, buf, sizeof buf)) {
    text = buf;
  } else if (s_codeValid) {
    const uint32_t code = s_code & 0xFFFFFFu;
    snprintf(buf, sizeof buf,
             "Filetype: Flipper SubGhz Key File\nVersion: 1\nFrequency: %lu\n"
             "Preset: %s\nProtocol: Princeton\nBit: 24\n"
             "Key: 00 00 00 00 00 %02X %02X %02X\nTE: 390\n",
             static_cast<unsigned long>(s_freqHz),
             strcmp(flipperPresetName(), "AM650") == 0
                 ? "FuriHalSubGhzPresetOok650Async"
                 : "FuriHalSubGhzPresetOok270Async",
             static_cast<unsigned>(code >> 16) & 0xFFu,
             static_cast<unsigned>(code >> 8) & 0xFFu, static_cast<unsigned>(code) & 0xFFu);
    text = buf;
  }
  if (!text) {
    Serial.println("[sg] fsub no decode");
    return;
  }
  if (!divrt::sdPresent() || sdio::ensureDir(kSubDir) != sdio::E_OK) {
    Serial.println("[sg] fsub no sd");
    return;
  }
  char path[48];
  buildProfilePath(path, sizeof path, name);
  const sdio::Err e = sdio::writeFile(path, text, strlen(text));
  Serial.printf("[sg] fsub %s: %s\n", path, e == sdio::E_OK ? "ok" : sdio::errName(e));
}

void subghzDebugSubload(const char* name) {
  while (name && *name == ' ') ++name;
  char err[40] = "";
  if (!name || !validProfileName(name) ||
      !loadSubFromPath(name, err, sizeof err)) {
    Serial.printf("[sg] subload %s: %s\n", name ? name : "", err[0] ? err : "bad name");
    return;
  }
  Serial.printf("[sg] subload %s: edges=%u freq=%.3f proto=%s key=%016llX bits=%u\n",
                name, static_cast<unsigned>(s_edgeCount),
                static_cast<float>(s_freqHz) / 1e6f,
                s_flipperValid ? s_flipper.protocol : "RAW",
                static_cast<unsigned long long>(s_flipperValid ? s_flipper.key : 0),
                static_cast<unsigned>(s_flipperValid ? s_flipper.bits : 0));
}

void subghzDebugDecode(uint8_t repeat) {
  decodeFlipperCapture(repeat);
  Serial.printf("[sg] decode ok=%d proto=%s key=%016llX bits=%u matches=%d edges=%u x%u\n",
                s_flipperValid ? 1 : 0, s_flipperValid ? s_flipper.protocol : "-",
                static_cast<unsigned long long>(s_flipperValid ? s_flipper.key : 0),
                static_cast<unsigned>(s_flipperValid ? s_flipper.bits : 0),
                s_flipperMatches, static_cast<unsigned>(s_edgeCount),
                static_cast<unsigned>(repeat));
}

void subghzDebugSave(const char* name) {
  char path[48];
  snprintf(path, sizeof path, "%s/%s", kSubDir, name);
  char note[96];
  const int n = snprintf(note, sizeof note, "code=%06lX bits=%u (debug)\n",
                         static_cast<unsigned long>(s_code),
                         static_cast<unsigned>(s_codeBits));
  File f = SD.open(path, FILE_WRITE);
  const bool ok = f && n > 0 && f.write(reinterpret_cast<const uint8_t*>(note),
                                        static_cast<size_t>(n)) == static_cast<size_t>(n);
  if (f) f.close();
  Serial.printf("[sg] save %s: %s\n", path, ok ? "ok" : "fail");
}

void subghzDebugRead(const char* name) {
  char path[48];
  snprintf(path, sizeof path, "%s/%s", kSubDir, name);
  char buf[192];
  size_t n = 0;
  const sdio::Err e = sdio::readFile(path, buf, sizeof buf - 1, &n);
  if (e == sdio::E_OK) {
    buf[n] = '\0';
    Serial.printf("[sg] %s: %s", path, buf);
  } else {
    Serial.printf("[sg] read %s: %s\n", path, sdio::errName(e));
  }
}

void subghzDebugCode(const char* hex) {
  const uint32_t v = static_cast<uint32_t>(strtoul(hex, nullptr, 16));
  s_code = v & 0xFFFFFFu;
  s_codeBits = 24;
  s_codeValid = true;
  synthEv1527();  // populate s_edgeCount/frames so replay accepts it
  Serial.printf("[sg] code=%06lX edges=%u\n", static_cast<unsigned long>(s_code),
                static_cast<unsigned>(s_edgeCount));
}

void subghzDebugTx() {
  char err[48] = "";
  uint8_t stage = 0;
  uint32_t tp = 0;
  for (int i = 0; i < 200; ++i) {
    const St st = radioBringUp(stage, true, tp, err, sizeof err);
    if (st == St::Ok) break;
    if (st == St::Fail) { Serial.printf("[sg] tx cfg fail: %s\n", err); return; }
    delay(1);
  }
  pinMode(kGdo0, OUTPUT);
  digitalWrite(kGdo0, LOW);
  ccStrobe(0x35);  // STX
  delay(2);
  uint8_t marc = 0;
  ccReadStatus(0x35, &marc);  // MARCSTATE
  Serial.printf("[sg] tx marcstate=0x%02x gdo0=%d heap=%u\n", marc,
                (int)digitalRead(kGdo0), (unsigned)ESP.getFreeHeap());
  ccStrobe(0x36);  // SIDLE
  radioIdle();
}

const SubghzInfo& subghzInfo() {
  g_info.pulses = s_edgeCount;
  g_info.rssi = s_lastRssi;
  g_info.ready = (s_edgeCount && s_frameCount) ? 1 : 0;
  g_info.replaying = (g_job == Job::Replay || g_job == Job::FileReplay) ? 1 : 0;
  return g_info;
}

// ── runtime RF profile console command ──────────────────────────────────────
// "SUBGHZ PROFILE"              print the current profile
// "SUBGHZ PROFILE RESET"        restore the R1 OOK defaults (keeps frequency)
// "SUBGHZ PROFILE k=v ..."      set any of: freq mod rate bw dev sync agc pa
void subghzDebugProfile(const char* args) {
  while (args && *args == ' ') ++args;
  if (args && strcasecmp(args, "reset") == 0) {
    s_profile = {2, 115.0f, 203.0f, 47.6f, false, 0, 0xC0};
    s_agc2 = 0x1C;
    Serial.println("[sg] profile reset");
  } else if (args && *args) {
    char buf[220];
    strncpy(buf, args, sizeof buf - 1);
    buf[sizeof buf - 1] = '\0';
    char* tok = strtok(buf, " ");
    bool ok = true;
    while (tok) {
      char* eq = strchr(tok, '=');
      if (!eq) { tok = strtok(nullptr, " "); continue; }
      *eq = '\0';
      const char* k = tok;
      const char* v = eq + 1;
      if (strcasecmp(k, "freq") == 0) {
        const float mhz = static_cast<float>(atof(v));
        const uint32_t hz = static_cast<uint32_t>(mhz * 1000000.0f + 0.5f);
        if ((hz >= 300000000UL && hz <= 500000000UL) ||
            (hz >= 779000000UL && hz <= 928000000UL)) {
          s_freqHz = hz;
          s_freqMhz = mhz;
        } else {
          ok = false;
        }
      } else if (strcasecmp(k, "mod") == 0) {
        if (!strcasecmp(v, "ook") || !strcasecmp(v, "ask")) s_profile.mod = 2;
        else if (!strcasecmp(v, "2fsk")) s_profile.mod = 0;
        else if (!strcasecmp(v, "gfsk")) s_profile.mod = 1;
        else if (!strcasecmp(v, "4fsk")) s_profile.mod = 3;
        else if (!strcasecmp(v, "msk")) s_profile.mod = 4;
        else ok = false;
      } else if (strcasecmp(k, "rate") == 0) {
        float r = static_cast<float>(atof(v));
        if (r < 0.6f) r = 0.6f;
        if (r > 600.0f) r = 600.0f;
        s_profile.rateKbps = r;
      } else if (strcasecmp(k, "bw") == 0) {
        float b = static_cast<float>(atof(v));
        if (b < 10.0f) b = 10.0f;
        if (b > 800.0f) b = 800.0f;
        s_profile.bwKhz = b;
      } else if (strcasecmp(k, "dev") == 0) {
        float d = static_cast<float>(atof(v));
        if (d < 0.0f) d = 0.0f;
        s_profile.devKhz = d;
      } else if (strcasecmp(k, "sync") == 0) {
        if (!strcasecmp(v, "off") || !strcasecmp(v, "0")) {
          s_profile.useSync = false;
          s_profile.syncWord = 0;
        } else {
          const unsigned long sw = strtoul(v, nullptr, 16) & 0xFFFFUL;
          s_profile.syncWord = static_cast<uint16_t>(sw);
          s_profile.useSync = sw != 0;
        }
      } else if (strcasecmp(k, "agc") == 0) {
        s_agc2 = static_cast<uint8_t>(strtoul(v, nullptr, 16) & 0xFFUL);
      } else if (strcasecmp(k, "pa") == 0) {
        s_profile.pa = static_cast<uint8_t>(strtoul(v, nullptr, 16) & 0xFFUL);
      } else if (strcasecmp(k, "reset") == 0) {
        s_profile = {2, 115.0f, 203.0f, 47.6f, false, 0, 0xC0};
        s_agc2 = 0x1C;
      } else {
        ok = false;
      }
      tok = strtok(nullptr, " ");
    }
    Serial.printf("[sg] profile %s\n", ok ? "ok" : "err");
  }
  const char* modName = "ook";
  if (s_profile.mod == 0) modName = "2fsk";
  else if (s_profile.mod == 1) modName = "gfsk";
  else if (s_profile.mod == 3) modName = "4fsk";
  else if (s_profile.mod == 4) modName = "msk";
  Serial.printf("[sg] profile freq=%.3f mod=%s rate=%.1f bw=%.1f dev=%.1f sync=%04X agc=0x%02X pa=0x%02X\n",
                static_cast<float>(s_freqHz) / 1e6f, modName,
                static_cast<float>(s_profile.rateKbps), static_cast<float>(s_profile.bwKhz),
                static_cast<float>(s_profile.devKhz),
                static_cast<unsigned>(s_profile.useSync ? s_profile.syncWord : 0),
                static_cast<unsigned>(s_agc2), static_cast<unsigned>(s_profile.pa));
}

}  // namespace divsvc
