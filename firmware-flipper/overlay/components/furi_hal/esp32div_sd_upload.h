#pragma once

/* Bring-up helper for ESP32-DIV V2: receive files over the CP2102 UART0
 * console link into the SD card (/ext). Needed because DIV has no native USB
 * OTG / mass-storage path. Triggered by the ASCII line "SDUP" at 115200 baud;
 * the binary protocol is implemented in esp32div_sd_upload.c and driven by
 * firmware-flipper/upload_sd.py. */
void esp32div_sd_upload_start(void);
