// New TFT shell skeleton (R3/R4 step 1) for ESP32-DIV V2.
// The shell owns the TFT only while shellActive(); OPEN LEGACY hands control
// back to the vendored legacy menu in ESP32-DIV.ino. No RF behaviour lives here.
#pragma once

/** Draw the shell home screen and take ownership of the TFT. */
void shellSetup();

/** Poll shell input; call from loop() while shellActive(). */
void shellLoop();

/** True while the shell owns the TFT (false after OPEN LEGACY handoff). */
bool shellActive();

/** Implemented in ESP32-DIV.ino: reset legacy paint state and repaint the old
 *  main menu. Called by ui_shell.cpp on the one-way LEGACY handoff. */
void divShellLegacyHandoff();

/** Implemented in ui_shell.cpp: repaint the category screen at the same page and
 *  focus after a native tool panel (ui_tool.cpp) hands the TFT back. */
void shellReturnFromTool();

// ── test hooks (serial "UI ..." commands, see div_debug.cpp) ───────────────
// Inject one key edge without touching the PCF8574: 'U','D','L','R','S'.
void shellInjectKey(char key);
// Inject a touch at screen coordinates (240x320 portrait).
void shellInjectTap(int16_t x, int16_t y);
// Open a tool id (e.g. "subghz.replay") through the same path as a tap.
bool shellOpenTool(const char* id);
// Return to the home grid.
void shellHome();
// One line of navigation state for UI INFO.
void shellInfo(char* out, size_t n);
