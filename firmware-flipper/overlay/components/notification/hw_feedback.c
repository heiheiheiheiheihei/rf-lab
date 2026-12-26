/**
 * @file hw_feedback.c
 * @brief On-board hardware feedback layer (WS2812 RGB + passive buzzer).
 *
 * Design constraints (ESP32-DIV V2, no PSRAM):
 *  - no new task, no heap allocation: one static FreeRTOS software timer
 *    (100 ms, 10 Hz LED refresh) runs in the existing timer daemon;
 *  - app/radio callbacks only update atomics, so CC1101/NRF24/IR/BLE/WiFi
 *    callbacks never wait on RMT, LEDC or a speaker mutex;
 *  - the WS2812 is only written when the rendered colour changes, and never
 *    while suspended (screen off / light sleep) or shut down;
 *  - the notification service keeps its ambient LED ownership while idle and
 *    is notified when this layer releases the strip again;
 *  - the buzzer is driven through furi_hal_speaker from the timer context and
 *    only when the speaker is free; stealth mode mutes it.
 */

#include "hw_feedback.h"

#include <furi.h>
#include <furi_hal_light.h>
#include <furi_hal_rtc.h>
#include <furi_hal_speaker.h>
#include <saved_struct.h>
#include <storage/storage.h>
#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/timers.h>

#define TAG "HwFeedback"

#define HW_FEEDBACK_SETTINGS_PATH    INT_PATH(".hw_feedback.settings")
#define HW_FEEDBACK_SETTINGS_MAGIC   0x48
#define HW_FEEDBACK_SETTINGS_VERSION 0x01

/* 10 Hz refresh: at the low end of the 10-20 Hz budget and long enough that
 * RMT frames never compete with radio traffic. */
#define HW_FEEDBACK_TICK_MS 100

#define HW_FEEDBACK_RX_PULSE_MS      200
#define HW_FEEDBACK_TX_PULSE_MS      200
#define HW_FEEDBACK_ERROR_PULSE_MS   600
#define HW_FEEDBACK_SUCCESS_PULSE_MS 300
#define HW_FEEDBACK_SIGNAL_HOLD_MS   1000

#define HW_FEEDBACK_PROMPT_GAP_MS 150
#define HW_FEEDBACK_SIGNAL_GAP_MS 300
#define HW_FEEDBACK_BEEP_CANCEL   0xFF

#define HW_FEEDBACK_TONE_MS_RX      100
#define HW_FEEDBACK_TONE_MS_TX      100
#define HW_FEEDBACK_TONE_MS_ERROR   200
#define HW_FEEDBACK_TONE_MS_SUCCESS 100

static const uint8_t hw_feedback_led_levels[HwFeedbackLevelCount] = {
    [HwFeedbackLevelLow] = 32,
    [HwFeedbackLevelMedium] = 80,
    [HwFeedbackLevelHigh] = 160,
};

static const float hw_feedback_buzzer_volumes[HwFeedbackLevelCount] = {
    [HwFeedbackLevelLow] = 0.20f,
    [HwFeedbackLevelMedium] = 0.32f,
    [HwFeedbackLevelHigh] = 0.45f,
};

static StaticTimer_t s_timer_storage;
static TimerHandle_t s_timer = NULL;
static bool s_loaded = false;

static volatile HwFeedbackSettings s_settings = {
    .led_mode = HwFeedbackLedModeBoth,
    .led_level = HwFeedbackLevelLow,
    .buzzer_mode = HwFeedbackBuzzerOff,
};

/* Event deadlines in furi ticks. Written from app/radio tasks, read by timer. */
static volatile uint32_t s_rx_until = 0;
static volatile uint32_t s_tx_until = 0;
static volatile uint32_t s_err_until = 0;
static volatile uint32_t s_ok_until = 0;
static volatile uint32_t s_signal_until = 0;
static volatile int8_t s_rssi = HW_FEEDBACK_RSSI_INVALID;

/* Sequence counters let the timer notice new RSSI/beep requests without a
 * lock. Fields are written before the release-increment of the sequence. */
static volatile uint32_t s_rssi_seq = 0;
static volatile uint32_t s_beep_req_seq = 0;
static volatile uint8_t s_beep_event = HwFeedbackEventRx;
static volatile int8_t s_beep_rssi = HW_FEEDBACK_RSSI_INVALID;

/* Timer-context state only. */
static uint32_t s_seen_rssi_seq = 0;
static uint32_t s_seen_beep_seq = 0;
static bool s_beep_owned = false;
static uint32_t s_beep_end = 0;
static uint32_t s_last_beep = 0;
static uint8_t s_last_r = 0, s_last_g = 0, s_last_b = 0;
static uint8_t s_last_lit = 0;
static bool s_last_color_valid = false;

/* Shared with notification service. */
static volatile bool s_led_active = false;
static HwFeedbackLedReleaseCallback s_release_cb = NULL;
static void* s_release_ctx = NULL;

static bool hw_feedback_rssi_is_valid(int8_t rssi) {
    return rssi != HW_FEEDBACK_RSSI_INVALID && rssi < 0;
}

/* Light the first `lit` LEDs of the chain (left-to-right signal bar) and keep
 * the remaining LEDs dark. Caller must be in timer context. */
static void hw_feedback_push_leds(uint8_t lit, uint8_t r, uint8_t g, uint8_t b) {
    const uint16_t count = furi_hal_light_pixel_count();
    if(lit > count) lit = count;
    for(uint16_t i = 0; i < count; i++) {
        if(i < lit) {
            furi_hal_light_set_pixel(i, r, g, b);
        } else {
            furi_hal_light_set_pixel(i, 0, 0, 0);
        }
    }
    furi_hal_light_refresh();
}

static uint8_t hw_feedback_rssi_level(int8_t rssi) {
    if(!hw_feedback_rssi_is_valid(rssi)) return 0;
    if(rssi >= -58) return 4;
    if(rssi >= -70) return 3;
    if(rssi >= -82) return 2;
    return 1;
}

static void hw_feedback_rssi_color(int8_t rssi, uint8_t level, uint8_t* r, uint8_t* g, uint8_t* b) {
    if(rssi >= -60) {
        *r = 0;
        *g = level;
        *b = 0;
    } else if(rssi >= -78) {
        *r = level;
        *g = (uint8_t)((level * 2U) / 3U);
        *b = 0;
    } else {
        *r = level;
        *g = 0;
        *b = 0;
    }
}

static bool hw_feedback_is_due(uint32_t deadline, uint32_t now) {
    return (int32_t)(deadline - now) > 0;
}

static void hw_feedback_stop_beep(void) {
    if(!s_beep_owned) return;
    if(furi_hal_speaker_is_mine()) {
        furi_hal_speaker_stop();
        furi_hal_speaker_release();
    }
    s_beep_owned = false;
}

static uint16_t hw_feedback_tone_freq(HwFeedbackEvent event, int8_t rssi) {
    switch(event) {
    case HwFeedbackEventTx:
        return 1200;
    case HwFeedbackEventError:
        return 500;
    case HwFeedbackEventSuccess:
        return 1800;
    case HwFeedbackEventRx:
    default:
        if(hw_feedback_rssi_is_valid(rssi)) {
            int32_t hz = 700 + ((int32_t)rssi + 95) * 24;
            if(hz < 700) hz = 700;
            if(hz > 2200) hz = 2200;
            return (uint16_t)hz;
        }
        return 1500;
    }
}

static uint32_t hw_feedback_tone_ms(HwFeedbackEvent event) {
    switch(event) {
    case HwFeedbackEventTx:
        return HW_FEEDBACK_TONE_MS_TX;
    case HwFeedbackEventError:
        return HW_FEEDBACK_TONE_MS_ERROR;
    case HwFeedbackEventSuccess:
        return HW_FEEDBACK_TONE_MS_SUCCESS;
    case HwFeedbackEventRx:
    default:
        return HW_FEEDBACK_TONE_MS_RX;
    }
}

static void hw_feedback_timer_cb(TimerHandle_t timer) {
    UNUSED(timer);

    const uint8_t led_mode = s_settings.led_mode;
    const uint8_t led_level = s_settings.led_level < HwFeedbackLevelCount ? s_settings.led_level :
                                                                              HwFeedbackLevelLow;
    const uint8_t buzzer_mode =
        s_settings.buzzer_mode < HwFeedbackBuzzerCount ? s_settings.buzzer_mode : HwFeedbackBuzzerOff;
    const uint32_t now = furi_get_tick();

    /* ---- buzzer ---- */
    if(s_beep_owned && !hw_feedback_is_due(s_beep_end, now)) {
        hw_feedback_stop_beep();
    }

    const uint32_t beep_seq = __atomic_load_n(&s_beep_req_seq, __ATOMIC_ACQUIRE);
    const bool new_beep_req = (beep_seq != s_seen_beep_seq);
    uint8_t beep_event = HwFeedbackEventRx;
    int8_t beep_rssi = HW_FEEDBACK_RSSI_INVALID;
    if(new_beep_req) {
        beep_event = s_beep_event;
        beep_rssi = s_beep_rssi;
        s_seen_beep_seq = beep_seq;
        if(beep_event == HW_FEEDBACK_BEEP_CANCEL) hw_feedback_stop_beep();
    }

    const uint32_t rssi_seq = __atomic_load_n(&s_rssi_seq, __ATOMIC_ACQUIRE);
    const bool new_rssi = (rssi_seq != s_seen_rssi_seq);
    if(new_rssi) s_seen_rssi_seq = rssi_seq;

    if(buzzer_mode == HwFeedbackBuzzerOff) {
        hw_feedback_stop_beep();
    } else if(!s_beep_owned && !furi_hal_rtc_is_flag_set(FuriHalRtcFlagStealthMode)) {
        bool want_prompt = false;
        bool want_signal = false;
        HwFeedbackEvent tone_event = HwFeedbackEventRx;
        int8_t tone_rssi = beep_rssi;

        if(new_beep_req && beep_event != HW_FEEDBACK_BEEP_CANCEL) {
            tone_event = (HwFeedbackEvent)beep_event;
            want_prompt = true;
        }
        if(buzzer_mode == HwFeedbackBuzzerSignal && new_rssi && !want_prompt) {
            const int8_t rssi = s_rssi;
            if(hw_feedback_rssi_is_valid(rssi)) {
                want_signal = true;
                tone_event = HwFeedbackEventRx;
                tone_rssi = rssi;
            }
        }

        if(want_prompt || want_signal) {
            const bool is_rx = (tone_event == HwFeedbackEventRx);
            const uint32_t gap = furi_ms_to_ticks(
                (want_signal || (buzzer_mode == HwFeedbackBuzzerSignal && is_rx)) ?
                    HW_FEEDBACK_SIGNAL_GAP_MS :
                    HW_FEEDBACK_PROMPT_GAP_MS);
            if(s_last_beep == 0 || (uint32_t)(now - s_last_beep) >= gap) {
                if(furi_hal_speaker_acquire(0)) {
                    furi_hal_speaker_start(
                        (float)hw_feedback_tone_freq(tone_event, tone_rssi),
                        hw_feedback_buzzer_volumes[led_level]);
                    s_beep_owned = true;
                    s_beep_end = now + furi_ms_to_ticks(hw_feedback_tone_ms(tone_event));
                    s_last_beep = now;
                }
            }
        }
    }

    /* ---- WS2812 chain (4 LEDs, first N lit = RSSI/energy bars) ---- */
    uint8_t r = 0, g = 0, b = 0, lit = 0;
    if(led_mode != HwFeedbackLedModeOff && furi_hal_light_pixel_count() > 0) {
        const uint16_t pixels = furi_hal_light_pixel_count();
        const uint8_t level = hw_feedback_led_levels[led_level];
        const bool rx_due = hw_feedback_is_due(s_rx_until, now);
        const bool tx_due = hw_feedback_is_due(s_tx_until, now);
        const bool err_due = hw_feedback_is_due(s_err_until, now);
        const bool ok_due = hw_feedback_is_due(s_ok_until, now);
        const int8_t rssi = s_rssi;
        const bool signal_valid =
            hw_feedback_is_due(s_signal_until, now) && hw_feedback_rssi_is_valid(rssi);

        if(err_due) {
            r = level;
            lit = (uint8_t)pixels;
        } else if(tx_due) {
            b = level;
            lit = (uint8_t)pixels;
        } else if(ok_due) {
            g = level;
            lit = (uint8_t)pixels;
        } else if(
            rx_due &&
            (led_mode == HwFeedbackLedModeActivity || led_mode == HwFeedbackLedModeBoth)) {
            if(led_mode == HwFeedbackLedModeBoth && signal_valid) {
                hw_feedback_rssi_color(rssi, level, &r, &g, &b);
                lit = hw_feedback_rssi_level(rssi);
            } else {
                g = level;
                lit = (uint8_t)pixels;
            }
        } else if(
            signal_valid &&
            (led_mode == HwFeedbackLedModeSignal || led_mode == HwFeedbackLedModeBoth)) {
            const uint8_t bars = hw_feedback_rssi_level(rssi);
            const uint8_t scaled = (uint8_t)(((uint16_t)level * (50U + bars * 12U)) / 100U);
            hw_feedback_rssi_color(rssi, scaled, &r, &g, &b);
            lit = bars;
        }
    }

    const bool want_active = lit > 0 && (r | g | b) != 0;
    if(want_active) {
        if(!__atomic_load_n(&s_led_active, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&s_led_active, true, __ATOMIC_RELEASE);
            s_last_color_valid = false;
        }
        if(furi_hal_light_is_ws2812_suspended()) {
            /* HAL blocks the push; force a rewrite after wake-up. */
            s_last_color_valid = false;
        } else if(
            !s_last_color_valid || lit != s_last_lit || r != s_last_r || g != s_last_g ||
            b != s_last_b) {
            hw_feedback_push_leds(lit, r, g, b);
            s_last_r = r;
            s_last_g = g;
            s_last_b = b;
            s_last_lit = lit;
            s_last_color_valid = true;
        }
    } else if(__atomic_load_n(&s_led_active, __ATOMIC_ACQUIRE)) {
        if(!furi_hal_light_is_ws2812_suspended()) {
            furi_hal_light_set_rgb_all(0, 0, 0);
        }
        __atomic_store_n(&s_led_active, false, __ATOMIC_RELEASE);
        s_last_color_valid = false;
        s_last_r = s_last_g = s_last_b = 0;
        s_last_lit = 0;
        HwFeedbackLedReleaseCallback cb = s_release_cb;
        void* ctx = s_release_ctx;
        if(cb) cb(ctx);
    }
}

static void hw_feedback_load_settings(void) {
    HwFeedbackSettings tmp = {
        .led_mode = HwFeedbackLedModeBoth,
        .led_level = HwFeedbackLevelLow,
        .buzzer_mode = HwFeedbackBuzzerOff,
    };
    if(saved_struct_load(
           HW_FEEDBACK_SETTINGS_PATH,
           &tmp,
           sizeof(tmp),
           HW_FEEDBACK_SETTINGS_MAGIC,
           HW_FEEDBACK_SETTINGS_VERSION)) {
        if(tmp.led_mode >= HwFeedbackLedModeCount) tmp.led_mode = HwFeedbackLedModeBoth;
        if(tmp.led_level >= HwFeedbackLevelCount) tmp.led_level = HwFeedbackLevelLow;
        if(tmp.buzzer_mode >= HwFeedbackBuzzerCount) tmp.buzzer_mode = HwFeedbackBuzzerOff;
        s_settings = tmp;
        FURI_LOG_I(
            TAG,
            "LOAD ok: led=%u level=%u buzzer=%u",
            (unsigned)s_settings.led_mode,
            (unsigned)s_settings.led_level,
            (unsigned)s_settings.buzzer_mode);
    } else {
        s_settings = tmp;
        FURI_LOG_I(TAG, "LOAD defaults: led=3 level=0 buzzer=0");
    }
    s_loaded = true;
}

void hw_feedback_init(void) {
    if(!s_loaded) hw_feedback_load_settings();
    if(!s_timer) {
        s_timer = xTimerCreateStatic(
            "HwFeedback",
            pdMS_TO_TICKS(HW_FEEDBACK_TICK_MS),
            pdTRUE,
            NULL,
            hw_feedback_timer_cb,
            &s_timer_storage);
        if(!s_timer) {
            FURI_LOG_E(TAG, "timer create failed");
        } else if(xTimerStart(s_timer, 0) != pdPASS) {
            FURI_LOG_E(TAG, "timer start failed");
        }
    }
}

const HwFeedbackSettings* hw_feedback_get_settings(void) {
    if(!s_loaded) hw_feedback_init();
    return (const HwFeedbackSettings*)&s_settings;
}

void hw_feedback_save_settings(void) {
    if(!s_loaded) hw_feedback_init();
    HwFeedbackSettings snapshot = {
        .led_mode = s_settings.led_mode,
        .led_level = s_settings.led_level,
        .buzzer_mode = s_settings.buzzer_mode,
    };
    if(!saved_struct_save(
           HW_FEEDBACK_SETTINGS_PATH,
           &snapshot,
           sizeof(snapshot),
           HW_FEEDBACK_SETTINGS_MAGIC,
           HW_FEEDBACK_SETTINGS_VERSION)) {
        FURI_LOG_E(TAG, "SAVE failed");
    } else {
        FURI_LOG_I(
            TAG,
            "SAVE ok: led=%u level=%u buzzer=%u",
            (unsigned)snapshot.led_mode,
            (unsigned)snapshot.led_level,
            (unsigned)snapshot.buzzer_mode);
    }
}

void hw_feedback_set_led_mode(uint8_t mode) {
    if(!s_loaded) hw_feedback_init();
    if(mode >= HwFeedbackLedModeCount) mode = HwFeedbackLedModeBoth;
    s_settings.led_mode = mode;
    if(mode == HwFeedbackLedModeOff) {
        s_rx_until = s_tx_until = s_err_until = s_ok_until = 0;
    }
    hw_feedback_save_settings();
}

void hw_feedback_set_led_level(uint8_t level) {
    if(!s_loaded) hw_feedback_init();
    if(level >= HwFeedbackLevelCount) level = HwFeedbackLevelLow;
    s_settings.led_level = level;
    hw_feedback_save_settings();
}

void hw_feedback_set_buzzer_mode(uint8_t mode) {
    if(!s_loaded) hw_feedback_init();
    if(mode >= HwFeedbackBuzzerCount) mode = HwFeedbackBuzzerOff;
    s_settings.buzzer_mode = mode;
    hw_feedback_save_settings();
}

void hw_feedback_event(HwFeedbackEvent event, int8_t rssi) {
    if(!s_loaded) hw_feedback_init();
    const uint32_t now = furi_get_tick();
    const int8_t valid_rssi = hw_feedback_rssi_is_valid(rssi) ? rssi : HW_FEEDBACK_RSSI_INVALID;

    switch(event) {
    case HwFeedbackEventRx:
        s_rx_until = now + furi_ms_to_ticks(HW_FEEDBACK_RX_PULSE_MS);
        break;
    case HwFeedbackEventTx:
        s_tx_until = now + furi_ms_to_ticks(HW_FEEDBACK_TX_PULSE_MS);
        break;
    case HwFeedbackEventError:
        s_err_until = now + furi_ms_to_ticks(HW_FEEDBACK_ERROR_PULSE_MS);
        break;
    case HwFeedbackEventSuccess:
        s_ok_until = now + furi_ms_to_ticks(HW_FEEDBACK_SUCCESS_PULSE_MS);
        break;
    default:
        break;
    }

    if(valid_rssi != HW_FEEDBACK_RSSI_INVALID) {
        s_rssi = valid_rssi;
        s_signal_until = now + furi_ms_to_ticks(HW_FEEDBACK_SIGNAL_HOLD_MS);
    }

    if(s_settings.buzzer_mode != HwFeedbackBuzzerOff) {
        s_beep_event = (uint8_t)event;
        s_beep_rssi = valid_rssi;
        __atomic_fetch_add(&s_beep_req_seq, 1U, __ATOMIC_RELEASE);
    }

    if(valid_rssi != HW_FEEDBACK_RSSI_INVALID &&
       (event == HwFeedbackEventRx || event == HwFeedbackEventSuccess)) {
        __atomic_fetch_add(&s_rssi_seq, 1U, __ATOMIC_RELEASE);
    }
}

void hw_feedback_rssi(int8_t rssi) {
    if(!s_loaded) hw_feedback_init();
    const uint32_t now = furi_get_tick();
    const bool valid = hw_feedback_rssi_is_valid(rssi);
    if(valid) {
        s_rssi = rssi;
        s_signal_until = now + furi_ms_to_ticks(HW_FEEDBACK_SIGNAL_HOLD_MS);
    } else {
        s_signal_until = 0;
        s_rssi = HW_FEEDBACK_RSSI_INVALID;
    }
    if(s_settings.buzzer_mode == HwFeedbackBuzzerSignal && valid) {
        __atomic_fetch_add(&s_rssi_seq, 1U, __ATOMIC_RELEASE);
    }
}

void hw_feedback_clear(void) {
    s_rx_until = 0;
    s_tx_until = 0;
    s_err_until = 0;
    s_ok_until = 0;
    s_signal_until = 0;
    s_rssi = HW_FEEDBACK_RSSI_INVALID;
    s_beep_event = HW_FEEDBACK_BEEP_CANCEL;
    s_beep_rssi = HW_FEEDBACK_RSSI_INVALID;
    __atomic_fetch_add(&s_beep_req_seq, 1U, __ATOMIC_RELEASE);
}

bool hw_feedback_led_active(void) {
    return __atomic_load_n(&s_led_active, __ATOMIC_ACQUIRE);
}

void hw_feedback_set_led_release_callback(HwFeedbackLedReleaseCallback callback, void* context) {
    s_release_cb = callback;
    s_release_ctx = context;
}
