// Serial OTA for the DIV: host streams an app image over the USB console and
// the device writes it to the inactive OTA slot, verifies SHA-256, flips the
// boot slot and reboots. No esptool, no backup dance for routine updates; the
// esptool path (div_flash.py) stays as the recovery route.
#pragma once

namespace divota {

// Returns true when the line was an OTA command (including errors).
// Commands:
//   OTA BEGIN <size> <sha256hex>   -> [ota] ready size=.. slot=ota_0|ota_1
//   OTA D <base64>                 -> [ota] ok <bytes written>
//   OTA END                        -> [ota] verify ok slot=.. (then reboot)
//   OTA ABORT                      -> [ota] aborted
//   OTA STATUS                     -> [ota] state=idle|writing written=.. total=..
bool handle(const char* line);

// True while an OTA session is armed/writing.
bool active();

// Confirm the running OTA slot after boot (mmap-based; direct reads are broken).
void confirmBoot();

}  // namespace divota
