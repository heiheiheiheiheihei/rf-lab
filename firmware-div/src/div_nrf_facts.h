// 2.4 GHz facts extracted from the vendored upstream ESP32-DIV firmware
// (MIT): ProtoKill / BleJammer channel lists, EsbReplay hop channels, MouseJack
// channel list and MouseJackInject payloads. Kept as plain data so both the
// legacy TFT features and the new non-blocking services share the same facts.
#pragma once
#include <stdint.h>

namespace divnrf {

static const uint8_t kBluetoothChannels[] = {
    32, 34, 46, 48, 50, 52, 0, 1, 2, 4, 6, 8, 22, 24, 26, 28, 30, 74, 76, 78, 80};
static const uint8_t kBleChannels[] = {2, 26, 80};
static const uint8_t kWifiChannels[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
static const uint8_t kUsbChannels[] = {40, 50, 60};
static const uint8_t kVideoChannels[] = {70, 75, 80};
static const uint8_t kRcChannels[] = {1, 3, 5, 7};
static const uint8_t kZigbeeChannels[] = {11, 15, 20, 25};
static const uint8_t kNrf24Channels[] = {76, 78, 79};

static const uint8_t kEsbReplayHopChannels[] = {2, 5, 10, 26, 40, 50, 60, 70,
                                                76, 78, 79, 80, 83};
static const uint8_t kMjChannels[] = {
    2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
    21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 32, 33, 35, 37, 40, 42, 44, 46, 48,
    50, 52, 55, 57, 60, 62, 65, 67, 68, 70, 72, 74, 76, 78, 80, 82};
static const uint8_t kMjPromiscAddr[5] = {0x55, 0x55, 0x55, 0x55, 0x55};
static const uint8_t kEsbPromiscAddr[5] = {0xAA, 0xAA, 0xAA, 0xAA, 0xAA};

static const char* const kInjPayloads[] = {
    "hello", "Hello World!", "test123", "ESP32-DIV", "CiferTech", "admin"};
static constexpr int kInjPayloadCount = sizeof(kInjPayloads) / sizeof(kInjPayloads[0]);

}  // namespace divnrf
