// TFT tool panels (R4/R5) for ESP32-DIV V2.
// Native panels for the 12 descriptor-backed tools (legacy == 0): one generic
// descriptor panel plus six specialized panels. Contract
// docs/06-div-ui-contract.md §4/§5.4; code boundaries
// firmware-div/docs/mvp1-design.md §1/§4. No RF behaviour lives here: every
// action is built as a divcore::CmdIn and handed to divsvc::dispatch().
#pragma once
#include <stdint.h>

namespace uitool {

/** Take over the TFT for DIV_TOOLS[toolIndex] and return to the category screen
 *  when close() runs. Returns false for legacy tools (the shell keeps its old
 *  one-way LEGACY path) or an invalid index. */
bool open(int toolIndex);

/** Poll input and repaint at <=5 Hz. shellLoop() calls this while active(). */
void loop();

/** True while the panel owns the TFT. */
bool active();

/** Leave the panel and hand the TFT back to the shell (repaints the category). */
void close();

/** One line of panel state for UI INFO. */
const char* info();

// ── serial test hooks, forwarded by ui_shell.cpp ────────────────────────────
void injectKey(char key);            // 'U','D','L','R','S' (one edge per char)
void injectTap(int16_t x, int16_t y);  // 240x320 portrait screen coordinates

}  // namespace uitool
