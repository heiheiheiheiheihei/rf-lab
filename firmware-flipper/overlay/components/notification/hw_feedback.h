/**
 * @file hw_feedback.h
 * @brief On-board hardware feedback layer (WS2812 RGB + passive buzzer).
 *
 * Radio/GUI code reports "activity" events (RX/TX/error/success) and, where a
 * real RSSI is available, the current signal strength. A single static
 * FreeRTOS timer (100 ms, existing timer daemon, no heap, no new task) maps
 * that state to the board WS2812 and buzzer. Notification service yields the
 * WS2812 while this layer is active and restores the ambient LED afterwards.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Pass as rssi when the radio has no numeric RSSI (e.g. NRF24 RPD, IR). */
#define HW_FEEDBACK_RSSI_INVALID ((int8_t)-128)

typedef enum {
    HwFeedbackLedModeOff = 0, /**< WS2812 left to the ambient LED setting */
    HwFeedbackLedModeActivity, /**< RX/TX/error/success flashes only */
    HwFeedbackLedModeSignal, /**< continuous RSSI colour/brightness, TX/error overlay */
    HwFeedbackLedModeBoth, /**< RSSI colour/brightness + RX pulse + TX/error overlay */
    HwFeedbackLedModeCount,
} HwFeedbackLedMode;

typedef enum {
    HwFeedbackLevelLow = 0,
    HwFeedbackLevelMedium,
    HwFeedbackLevelHigh,
    HwFeedbackLevelCount,
} HwFeedbackLevel;

typedef enum {
    HwFeedbackBuzzerOff = 0,
    HwFeedbackBuzzerPrompt, /**< short beep on RX/TX/error/success events */
    HwFeedbackBuzzerSignal, /**< prompt tones + RSSI-dependent signal tone */
    HwFeedbackBuzzerCount,
} HwFeedbackBuzzerMode;

typedef enum {
    HwFeedbackEventRx = 0,
    HwFeedbackEventTx,
    HwFeedbackEventError,
    HwFeedbackEventSuccess,
} HwFeedbackEvent;

typedef struct {
    uint8_t led_mode;
    uint8_t led_level;
    uint8_t buzzer_mode;
} HwFeedbackSettings;

/** Load persisted settings and start the static 100 ms feedback timer.
 *  Idempotent; safe to call from the notification service after SD mount. */
void hw_feedback_init(void);

/** Current settings (never NULL; defaults are used until loaded). */
const HwFeedbackSettings* hw_feedback_get_settings(void);

void hw_feedback_set_led_mode(uint8_t mode);
void hw_feedback_set_led_level(uint8_t level);
void hw_feedback_set_buzzer_mode(uint8_t mode);

/** Persist the current settings (SD via saved_struct, NVS fallback). */
void hw_feedback_save_settings(void);

/** Report a single activity event. rssi may be HW_FEEDBACK_RSSI_INVALID. */
void hw_feedback_event(HwFeedbackEvent event, int8_t rssi);

/** Report a fresh RSSI sample without an event pulse (continuous scan). */
void hw_feedback_rssi(int8_t rssi);

/** Clear all LED/buzzer activity (call when leaving a radio screen). */
void hw_feedback_clear(void);

/** True while the feedback layer owns the WS2812 (notification must not write). */
bool hw_feedback_led_active(void);

typedef void (*HwFeedbackLedReleaseCallback)(void* context);

/** Called from the timer context when the feedback layer releases the LED.
 *  Must not block; the notification service only queues a LedCheck message. */
void hw_feedback_set_led_release_callback(HwFeedbackLedReleaseCallback callback, void* context);

#ifdef __cplusplus
}
#endif
