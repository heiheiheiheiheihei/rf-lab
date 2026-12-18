// sys.settings / tools.sd_manager service.
//
// sys.settings mutates the *RAM* AppSettings only (SETTINGS_PATH is not written):
// the console runs while the shell owns the screen and the SD bus may be torn down
// by a radio service at any moment, so a settingsSave() here could block on a
// remount or persist a half-applied state. The legacy Settings page still owns
// persistence; the .ino re-applies settings().theme to the palette on every loop
// iteration, so a RAM change is visible immediately.
//
// tools.sd_manager is read-only in MVP-1 (the descriptor declares only `list`).
//
// SD helper (div_svc_sys.h) is shared with the subghz/ir services because all of
// them sit on the same HSPI bus as the CC1101/nRF24 radios.

#include <Arduino.h>
#include <SD.h>
#include <stdio.h>
#include <string.h>

#include "div_rt.h"
#include "div_services.h"
#include "div_svc.h"
#include "div_svc_sys.h"
#include "SettingsStore.h"
#include "shared.h"
#include "utils.h"

namespace divsvc {
namespace {

// ── shared SdRow table (declared in div_services.h) ─────────────────────────
constexpr int kRowCap = 32;
SdRow g_rows[kRowCap];
int g_rowCount = 0;
sdio::Err g_lastErr = sdio::E_OK;

const char* baseName(const char* p) {
  const char* s = strrchr(p, '/');
  return s ? s + 1 : p;
}

// ── sys.settings state ──────────────────────────────────────────────────────
const char* kThemeNames[2] = {"dark", "light"};
// The descriptor exposes amber|green|cyan|red; SettingsStore has 7 presets
// (0 Orange, 1 Green, 2 Red, 3 Cyan, 4 Purple, 5 Yellow, 6 White).
const char* kAccentNames[4] = {"amber", "green", "cyan", "red"};
const uint8_t kAccentPreset[4] = {0, 1, 3, 2};

int accentIdxFromPreset(uint8_t preset) {
  for (int i = 0; i < 4; ++i)
    if (kAccentPreset[i] == preset) return i;
  return 0;
}
uint8_t presetFromAccentIdx(int idx) {
  if (idx < 0 || idx > 3) return 0;
  return kAccentPreset[idx];
}
uint8_t brightnessPctFromRaw(uint8_t raw) {
  return static_cast<uint8_t>((raw * 100u + 127u) / 255u);
}
uint8_t brightnessRawFromPct(uint8_t pct) {
  if (pct < 10) pct = 10;
  if (pct > 100) pct = 100;
  return static_cast<uint8_t>((pct * 255u + 50u) / 100u);
}

const char* g_settingsState = "idle";
const char* g_sdState = "idle";

// ── job (one at a time; a second cmd while busy gets BUSY) ──────────────────
enum class Job : uint8_t { None, SettingsApply, SettingsRefresh, SdList };
Job g_job = Job::None;
char g_jobTool[24] = "";
char g_jobAction[16] = "";
uint32_t g_jobCseq = 0;
uint32_t g_jobStartMs = 0;

uint8_t g_reqBrightnessPct = 80;
uint8_t g_reqTheme = 0;      // 0 dark, 1 light
uint8_t g_reqAccent = 0;     // index into kAccentNames
char g_reqPath[36] = "/";

// ── helpers ────────────────────────────────────────────────────────────────
const divcore::ParamVal* findParam(const divcore::CmdIn& c, const char* k) {
  for (int i = 0; i < c.nparams; ++i)
    if (strcmp(c.params[i].k, k) == 0) return &c.params[i];
  return nullptr;
}

void armJob(Job j, const divcore::CmdIn& c) {
  g_job = j;
  g_jobCseq = c.cseq;
  snprintf(g_jobTool, sizeof g_jobTool, "%s", c.tool);
  snprintf(g_jobAction, sizeof g_jobAction, "%s", c.action);
  g_jobStartMs = millis();
}

void finishJob(bool ok, uint16_t code, const char* line, const char* data) {
  divrt::emitDone(g_jobTool, g_jobAction, g_jobCseq, ok ? 1 : 0, code, line, data,
                  millis() - g_jobStartMs);
  g_job = Job::None;
}

bool validDirPath(const char* p) {
  if (!p || p[0] != '/') return false;
  const size_t n = strlen(p);
  if (n == 0 || n > 32) return false;
  if (strstr(p, "..")) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = p[i];
    if (c < 0x20 || c > 0x7e) return false;
  }
  return true;
}

void settingsSnapshotJson(char* out, size_t n, const char* state, bool extra) {
  const AppSettings& s = settings();
  divcore::Json j(out, n);
  j.ch('{');
  j.key("state"); j.str(state);
  j.raw(",\"heap\":"); j.unum(ESP.getFreeHeap());
  j.raw(",\"sd\":"); j.raw(divrt::sdPresent() ? "true" : "false");
  j.raw(",\"fw\":"); j.str(DIV_VERSION);
  if (extra) {
    j.raw(",\"brightness\":"); j.unum(brightnessPctFromRaw(s.brightness));
    j.raw(",\"theme\":"); j.str(kThemeNames[s.theme == Theme::Light ? 1 : 0]);
    j.raw(",\"accent\":");
    j.str(kAccentNames[accentIdxFromPreset(s.accentColor)]);
    j.raw(",\"accent_idx\":"); j.unum(static_cast<unsigned long long>(s.accentColor));
  }
  j.ch('}');
  j.size();
}

void emitSettingsDone(bool ok, uint16_t code, const char* line, uint32_t startMs) {
  char data[200];
  settingsSnapshotJson(data, sizeof data, ok ? "applied" : "error", true);
  g_settingsState = ok ? "applied" : "error";
  divrt::emitDone("sys.settings", g_jobAction, g_jobCseq, ok ? 1 : 0, code, line, data,
                  millis() - startMs);
  g_job = Job::None;
}

}  // namespace

// ── sdio implementation (used by subghz/ir too) ─────────────────────────────
namespace sdio {

bool ready() {
  // isSDCardAvailable() re-latches SD_CD, soft-remounts on the live bus (same
  // SCK/MISO/MOSI as the radios) and only does the destructive reclaim when no
  // radio feature owns the bus (utils.cpp). That is exactly the mount contract
  // the subghz/ir services need after a CC1101 or IR session.
  if (isSDCardAvailable()) return true;
  if (!divrt::sdPresent()) return false;  // card-detect says empty
  restoreSdAfterSharedSpi();
  if (isSDCardAvailable()) return true;
  g_lastErr = E_NOCARD;
  return false;
}

Err ensureDir(const char* dir) {
  if (!ready()) return (g_lastErr = E_NOCARD);
  if (SD.exists(dir)) return (g_lastErr = E_OK);
  if (SD.mkdir(dir)) return (g_lastErr = E_OK);
  // Some cores want the leading '/' stripped.
  if (dir && dir[0] == '/' && SD.mkdir(dir + 1)) return (g_lastErr = E_OK);
  return (g_lastErr = E_IO);
}

int listAny(const char* dir, int maxRows, const char* const* suffixes, int suffixCount) {
  g_rowCount = 0;
  g_lastErr = E_OK;
  if (maxRows > kRowCap) maxRows = kRowCap;
  if (!ready()) { g_lastErr = E_NOCARD; return -1; }
  if (!SD.exists(dir)) { g_lastErr = E_NODIR; return -1; }
  File d = SD.open(dir);
  if (!d) { g_lastErr = E_IO; return -1; }
  if (!d.isDirectory()) { d.close(); g_lastErr = E_NODIR; return -1; }

  int n = 0;
  // Bounded scan: a FAT directory can be enumerated forever on a damaged card.
  for (int guard = 0; guard < 256; ++guard) {
    File f = d.openNextFile();
    if (!f) break;
    if (f.isDirectory()) { f.close(); continue; }
    const char* nm = baseName(f.name());
    if (!nm || !nm[0] || nm[0] == '.') { f.close(); continue; }
    bool match = suffixCount <= 0 || !suffixes;
    if (!match) {
      const size_t L = strlen(nm);
      for (int si = 0; si < suffixCount && !match; ++si) {
        const char* suffix = suffixes[si];
        if (!suffix || !*suffix) { match = true; break; }
        const size_t sl = strlen(suffix);
        if (L >= sl && strcmp(nm + L - sl, suffix) == 0) match = true;
      }
    }
    if (match && n < maxRows) {
      snprintf(g_rows[n].name, sizeof g_rows[n].name, "%s", nm);
      g_rows[n].size = static_cast<uint32_t>(f.size());
      ++n;
    }
    f.close();
  }
  d.close();
  g_rowCount = n;
  return n;
}

int list(const char* dir, int maxRows, const char* suffix) {
  const char* one = suffix;
  return listAny(dir, maxRows, suffix ? &one : nullptr, suffix ? 1 : 0);
}

Err writeFile(const char* path, const void* data, size_t n) {
  if (!ready()) return (g_lastErr = E_NOCARD);
  File f = SD.open(path, FILE_WRITE);
  if (!f) return (g_lastErr = E_IO);
  const size_t w = (n && data) ? f.write(static_cast<const uint8_t*>(data), n) : 0;
  f.close();
  if (w != n) return (g_lastErr = E_IO);
  return (g_lastErr = E_OK);
}

Err readFile(const char* path, void* buf, size_t cap, size_t* outN) {
  if (outN) *outN = 0;
  if (!ready()) return (g_lastErr = E_NOCARD);
  File f = SD.open(path, FILE_READ);
  if (!f) return (g_lastErr = E_IO);
  const size_t size = static_cast<size_t>(f.size());
  if (size > cap) { f.close(); return (g_lastErr = E_TOOBIG); }
  const size_t r = size ? f.read(static_cast<uint8_t*>(buf), size) : 0;
  f.close();
  if (r != size) return (g_lastErr = E_IO);
  if (outN) *outN = size;
  return (g_lastErr = E_OK);
}

Err removeFile(const char* path) {
  if (!ready()) return (g_lastErr = E_NOCARD);
  if (!SD.exists(path)) return (g_lastErr = E_NODIR);
  if (!SD.remove(path)) return (g_lastErr = E_IO);
  return (g_lastErr = E_OK);
}

Err lastErr() { return g_lastErr; }

const char* errName(Err e) {
  switch (e) {
    case E_OK: return "ok";
    case E_NOCARD: return "no card";
    case E_NODIR: return "no dir";
    case E_IO: return "io";
    case E_TOOBIG: return "too big";
  }
  return "io";
}

}  // namespace sdio

// ── service ────────────────────────────────────────────────────────────────
namespace {

bool owns_(const char* tool) {
  return strcmp(tool, "sys.settings") == 0 || strcmp(tool, "tools.sd_manager") == 0;
}

void begin_() {}

uint16_t dispatch_(const divcore::CmdIn& c, char* why, size_t whyN,
                   const char** busyGroup) {
  if (g_job != Job::None) {
    if (busyGroup) *busyGroup = "";
    if (why && whyN) snprintf(why, whyN, "sys busy");
    return divcore::BUSY;
  }

  if (strcmp(c.tool, "sys.settings") == 0) {
    const AppSettings& s = settings();
    g_reqBrightnessPct = brightnessPctFromRaw(s.brightness);
    g_reqTheme = (s.theme == Theme::Light) ? 1 : 0;
    g_reqAccent = static_cast<uint8_t>(accentIdxFromPreset(s.accentColor));

    const divcore::ParamVal* b = findParam(c, "brightness");
    if (b && b->is_num) g_reqBrightnessPct = static_cast<uint8_t>(b->num);
    const divcore::ParamVal* th = findParam(c, "theme");
    if (th && th->is_str) g_reqTheme = (strcmp(th->s, "light") == 0) ? 1 : 0;
    const divcore::ParamVal* ac = findParam(c, "accent");
    if (ac && ac->is_str) {
      g_reqAccent = 0;
      for (int i = 0; i < 4; ++i)
        if (strcmp(ac->s, kAccentNames[i]) == 0) g_reqAccent = static_cast<uint8_t>(i);
    }
    if (strcmp(c.action, "apply") == 0) {
      g_settingsState = "idle";
      armJob(Job::SettingsApply, c);
      return divcore::OK;
    }
    if (strcmp(c.action, "refresh") == 0) {
      armJob(Job::SettingsRefresh, c);
      return divcore::OK;
    }
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }

  // tools.sd_manager
  if (strcmp(c.action, "list") != 0) {
    if (why && whyN) snprintf(why, whyN, "action");
    return divcore::UNSUPPORTED;
  }
  // The SD card sits on the same HSPI bus the radio services hold; reading the
  // card while they own the bus would corrupt both, so report BUSY honestly.
  if (divrt::heldGroups() & divrt::GRP_SPI) {
    if (busyGroup) *busyGroup = divrt::heldNames();
    if (why && whyN) snprintf(why, whyN, "spi busy");
    return divcore::BUSY;
  }
  snprintf(g_reqPath, sizeof g_reqPath, "/");
  const divcore::ParamVal* p = findParam(c, "path");
  if (p && p->is_str) {
    if (!validDirPath(p->s)) {
      if (why && whyN) snprintf(why, whyN, "path");
      return divcore::BAD_PARAM;
    }
    snprintf(g_reqPath, sizeof g_reqPath, "%s", p->s);
  }
  g_sdState = "listing";
  armJob(Job::SdList, c);
  return divcore::OK;
}

void tick_(uint32_t now) {
  (void)now;
  if (g_job == Job::None) return;

  if (g_job == Job::SettingsApply) {
    const uint32_t start = g_jobStartMs;
    AppSettings& s = settings();
    s.brightness = brightnessRawFromPct(g_reqBrightnessPct);
    s.theme = (g_reqTheme == 1) ? Theme::Light : Theme::Dark;
    s.accentColor = presetFromAccentIdx(g_reqAccent);
    ::setBrightness(s.brightness);
    applyThemeToPalette(s.theme);
    char line[121];
    snprintf(line, sizeof line, "OK settings bright=%u%% theme=%s accent=%s (ram)",
             static_cast<unsigned>(g_reqBrightnessPct), kThemeNames[g_reqTheme],
             kAccentNames[g_reqAccent]);
    emitSettingsDone(true, divcore::OK, line, start);
    return;
  }

  if (g_job == Job::SettingsRefresh) {
    const uint32_t start = g_jobStartMs;
    char line[121];
    const AppSettings& s = settings();
    snprintf(line, sizeof line, "OK settings bright=%u%% theme=%s accent=%s",
             static_cast<unsigned>(brightnessPctFromRaw(s.brightness)),
             kThemeNames[s.theme == Theme::Light ? 1 : 0],
             kAccentNames[accentIdxFromPreset(s.accentColor)]);
    emitSettingsDone(true, divcore::OK, line, start);
    return;
  }

  if (g_job == Job::SdList) {
    const uint32_t start = g_jobStartMs;
    const int n = sdio::list(g_reqPath, kRowCap, nullptr);
    char line[121];
    char data[96];
    if (n < 0) {
      const sdio::Err e = sdio::lastErr();
      g_sdState = "error";
      if (e == sdio::E_NOCARD) {
        snprintf(line, sizeof line, "SD ABSENT");
        divrt::emitDone("tools.sd_manager", g_jobAction, g_jobCseq, 0, divcore::HW_FAULT,
                        line, "{\"files\":0,\"err\":\"sd_absent\"}", millis() - start);
      } else {
        snprintf(line, sizeof line, "NO DIR %s", g_reqPath);
        divrt::emitDone("tools.sd_manager", g_jobAction, g_jobCseq, 0, divcore::BAD_PARAM,
                        line, "{\"files\":0,\"err\":\"no_dir\"}", millis() - start);
      }
      g_job = Job::None;
      return;
    }
    g_sdState = "idle";
    snprintf(line, sizeof line, "OK %s files=%d", g_reqPath, n);
    snprintf(data, sizeof data, "{\"files\":%d,\"path\":\"%s\"}", n, g_reqPath);
    divrt::emitDone("tools.sd_manager", g_jobAction, g_jobCseq, 1, divcore::OK, line, data,
                    millis() - start);
    g_job = Job::None;
    return;
  }
}

size_t status_(const char* tool, char* out, size_t n) {
  if (!n) return 0;
  out[0] = '\0';
  divcore::Json j(out, n);
  if (strcmp(tool, "sys.settings") == 0) {
    // Only the descriptor-declared status keys (contract §5.3.1); the requested
    // brightness/theme/accent are reported in the `done` event data instead.
    char buf[160];
    settingsSnapshotJson(buf, sizeof buf, g_settingsState, false);
    j.raw(buf);
  } else if (strcmp(tool, "tools.sd_manager") == 0) {
    j.ch('{');
    j.key("state"); j.str(g_sdState);
    j.raw(",\"files\":"); j.unum(static_cast<unsigned long long>(g_rowCount < 0 ? 0 : g_rowCount));
    j.ch('}');
  } else {
    j.raw("{}");
  }
  j.size();
  return j.len;
}

}  // namespace

const Service kSysService = {"sys", owns_, begin_, tick_, dispatch_, status_};

int sdRows() { return g_rowCount < 0 ? 0 : g_rowCount; }

const SdRow* sdRow(int i) {
  if (i < 0 || i >= g_rowCount) return nullptr;
  return &g_rows[i];
}

}  // namespace divsvc
