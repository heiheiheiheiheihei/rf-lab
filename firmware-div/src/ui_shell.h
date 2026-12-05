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
