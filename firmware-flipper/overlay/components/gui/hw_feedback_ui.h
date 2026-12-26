/**
 * @file hw_feedback_ui.h
 * @brief Shared 4-bar RSSI / energy indicator for the 128x64 UI.
 *
 * Header-only so every app view can draw the same compact 11x8 px indicator
 * without a new library dependency or framebuffer. Values are real readings
 * from the active radio; -128 (invalid) renders the empty baseline slots.
 */
#pragma once

#include <gui/canvas.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HW_FEEDBACK_UI_BAR_COUNT    4
#define HW_FEEDBACK_UI_BAR_WIDTH    11
#define HW_FEEDBACK_UI_INVALID_RSSI (-128)

static inline bool hw_feedback_ui_rssi_valid(int rssi) {
    return rssi > -128 && rssi < 0;
}

/** Map a real RSSI in dBm to 0..4 bars (monotonic with signal strength). */
static inline uint8_t hw_feedback_ui_rssi_level(int rssi) {
    if(!hw_feedback_ui_rssi_valid(rssi)) return 0;
    if(rssi >= -58) return 4;
    if(rssi >= -70) return 3;
    if(rssi >= -82) return 2;
    return 1;
}

/** Map a 0..125 RPD/energy level (NRF24, not dBm) to 0..4 bars. */
static inline uint8_t hw_feedback_ui_energy_level(uint8_t level) {
    if(level == 0) return 0;
    if(level >= 70) return 4;
    if(level >= 45) return 3;
    if(level >= 20) return 2;
    return 1;
}

/** Draw 4 bars with the current canvas colour; baseline is the bottom row. */
static inline void hw_feedback_ui_draw_level_bars(
    Canvas* canvas,
    int x,
    int baseline,
    uint8_t level) {
    static const uint8_t heights[HW_FEEDBACK_UI_BAR_COUNT] = {2, 4, 6, 8};
    if(level > HW_FEEDBACK_UI_BAR_COUNT) level = HW_FEEDBACK_UI_BAR_COUNT;
    for(uint8_t i = 0; i < HW_FEEDBACK_UI_BAR_COUNT; i++) {
        const int bx = x + (int)i * 3;
        if(i < level) {
            const uint8_t h = heights[i];
            canvas_draw_box(canvas, bx, baseline - h + 1, 2, h);
        } else {
            canvas_draw_box(canvas, bx, baseline, 2, 1);
        }
    }
}

static inline void hw_feedback_ui_draw_signal_bars(
    Canvas* canvas,
    int x,
    int baseline,
    int rssi) {
    hw_feedback_ui_draw_level_bars(canvas, x, baseline, hw_feedback_ui_rssi_level(rssi));
}

#ifdef __cplusplus
}
#endif
