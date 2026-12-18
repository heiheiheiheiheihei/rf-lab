// DIV BLE control channel (R6): the same JSON envelopes as HTTP, delivered as
// newline-terminated lines over a Nordic-UART style GATT service.
//
//   service 5a3d0001-...  RX 5a3d0002 (write, client -> device)
//                         TX 5a3d0003 (notify, device -> client)
//   name RF-Lab-DIV (same GATT shape as the C3 client)
//
// Auth is app-level only: `{"t":"auth","pin":"1234"}` (a bare "1234" is also
// accepted for compatibility with the R1 probe). Five wrong PINs disconnect.
// This is not pairing/encryption — see docs/06-div-ui-contract.md §3.11.
#pragma once
#include <stdint.h>

namespace divble {
void begin();          // after ensureBleStackReady(); starts advertising
void tick();           // pumps state/event notifications and drains the TX queue
bool connected();
uint16_t mtu();
uint16_t connIntervalMs();  // negotiated interval, for diagnostics
uint32_t txQueued();        // bytes waiting in the TX ring
uint32_t txDropped();       // lines dropped because the ring was full
bool advertising();
// While a service owns the advertiser (ble.spoofer/sour_apple/airtag_spoof), the
// console must not stop/restart advertising in its auto-management branch.
void setAdvertiseOverride(bool on);
// Restore the control advertisement (name + GATT UUID) after an override tool ends.
void restoreAdvertising();
}  // namespace divble
