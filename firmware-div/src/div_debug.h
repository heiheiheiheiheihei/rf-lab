// Serial test hooks for the DIV shell: inject keys/taps and dump the TFT as RLE.
//
//   UI INFO            one navigation state line
//   UI HOME            back to the home grid
//   UI TOOL <id>       open a tool page (e.g. subghz.replay)
//   UI KEY U|D|L|R|S   inject one PCF8574-style edge
//   UI TAP <x> <y>     inject a touch at 240x320 screen coordinates
//   UI SNAP            RLE dump: "SNAP 240 320" then <pixel><count> hex pairs
//   UI PING            liveness
//
//   SERIAL JSON        switch the console into the envelope channel: every line
//                      starting with '{' is a divcore command, and every ack /
//                      event is printed as one JSON line (same path as BLE, so
//                      scripts see identical envelopes). The USB cable is the
//                      trust boundary, exactly like UI TAP.
//   SERIAL OFF         back to plain text commands.
//
// Host side: firmware-div/tools/div_ui.py (TFT), firmware-div/tools/div_console.py
// (serial JSON). Commands only run while the shell
// owns the screen, so they never race a legacy feature's own serial CLI.
#pragma once

namespace divdebug {
void tick();
}  // namespace divdebug
