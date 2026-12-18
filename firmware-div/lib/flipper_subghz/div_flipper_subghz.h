// RF-Lab DIV wrapper around the vendored Flipper Zero Sub-GHz protocol
// library (GPL-3.0, see LICENSE-GPL-3.0.txt). The wrapper is Arduino-free so
// firmware-div and the host tests compile the same code.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIVF_PROTOCOL_NAME_MAX 32
#define DIVF_PRESET_NAME_MAX 40
#define DIVF_SUB_TEXT_MAX 640

typedef struct divf_signal {
  char protocol[DIVF_PROTOCOL_NAME_MAX];
  uint64_t key;
  uint8_t bits;
  uint32_t te;
  uint32_t guard_time;
  uint32_t freq_hz;
  char preset[DIVF_PRESET_NAME_MAX];
  // Full "Flipper SubGhz Key File" text produced by the decoder serialize
  // path (empty for RAW signals / synthesized signals).
  char sub_text[DIVF_SUB_TEXT_MAX];
} divf_signal_t;

// Feed one capture through every selected Flipper decoder. levels[i] is the
// level (0/1) of segment i with durations_us[i]. Returns true when at least one
// protocol completed; chooses the match with the most bits (first wins ties).
// preset_name is an "AM270"/"AM650" style name understood by Flipper's generic
// serializer; freq_hz is written into the serialized .sub text.
typedef uint16_t (*divf_duration_fn)(size_t idx, void* context);
typedef uint8_t (*divf_level_fn)(size_t idx, void* context);
typedef void (*divf_edge_cb)(uint16_t duration_us, uint8_t level, void* context);

bool divf_decode(
    const uint16_t* durations_us,
    const uint8_t* levels,
    size_t count,
    uint32_t freq_hz,
    const char* preset_name,
    divf_signal_t* out,
    int* matches);

// Same decode, fed through accessors so the firmware does not need a second
// full-size edge buffer (it keeps the capture in a packed volatile bitmap).
bool divf_decode_iter(
    divf_duration_fn durations,
    divf_level_fn levels,
    void* context,
    size_t count,
    uint32_t freq_hz,
    const char* preset_name,
    divf_signal_t* out,
    int* matches);

// Synthesize one frame (Repeat forced to 1) from a Flipper .sub Key File.
bool divf_encode_key(
    const char* sub_text,
    uint16_t* durations_us,
    uint8_t* levels,
    size_t max_edges,
    size_t* edge_count,
    char* err,
    size_t err_n);

bool divf_encode_key_cb(
    const char* sub_text,
    size_t max_edges,
    divf_edge_cb out,
    void* context,
    size_t* edge_count,
    char* err,
    size_t err_n);

// Parse a .sub file (Key or RAW), fill sig and the edge list. kind_out gets
// "KEY" or "RAW". For KEY the edges are synthesized by the Flipper encoder.
bool divf_load_sub(
    const char* text,
    char* kind_out,
    size_t kind_n,
    divf_signal_t* sig,
    uint16_t* durations_us,
    uint8_t* levels,
    size_t max_edges,
    size_t* edge_count,
    uint32_t* freq_hz,
    char* err,
    size_t err_n);

bool divf_load_sub_cb(
    const char* text,
    char* kind_out,
    size_t kind_n,
    divf_signal_t* sig,
    size_t max_edges,
    divf_edge_cb out,
    void* context,
    size_t* edge_count,
    uint32_t* freq_hz,
    char* err,
    size_t err_n);

// Copy the serialized Key text out (returns false when sig has none).
bool divf_build_key_sub(const divf_signal_t* sig, char* out, size_t out_n);

int divf_protocol_count(void);
const char* divf_protocol_name(int idx);

#ifdef __cplusplus
}
#endif
