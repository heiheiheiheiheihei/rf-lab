/**
 * @file target_input.c
 * Input driver: ESP32-DIV V2.0 PCF8574 5-key pad over I2C.
 *
 * Hardware (verified in docs/evidence/2026-12-05-div-v2-bringup.md):
 *   PCF8574 at 0x20 on I2C pins SDA=GPIO8 / SCL=GPIO9 (I2C_NUM_0).
 *   Key bits (active low; 0 = pressed):
 *     UP = bit7, DOWN = bit5, LEFT = bit3, RIGHT = bit4, SELECT = bit6.
 *   There is NO sixth physical BACK key.
 *   For boards with BOARD_INPUT_DPAD_ROTATE=1 (DIV landscape, antennas left),
 *   the physical keys are mapped to rotated logical directions.
 *
 * Event model follows the Flipper input sequence (same as targets/paradoxt):
 *   Press on the debounced down edge, Long after INPUT_LONG_PRESS_MS,
 *   Repeat while held, Short (if no Long) and Release on the up edge.
 *
 * BACK mapping: holding SELECT for INPUT_LONG_PRESS_MS emits a complete
 * Short-Back sequence (Press/Short/Release Back) instead of Ok Long. This is
 * the same compromise as the T-Embed port (no dedicated Back key): views
 * react to InputTypeShort + InputKeyBack. Long-Ok actions (e.g. the desktop
 * lock menu) are therefore unavailable until a dedicated key or the XPT2046
 * touch panel is wired in.
 *
 * The I2C bus itself is normally installed by furi_hal_power_init() on the
 * BOARD_PIN_QWIIC_* pins (same GPIO8/9); this driver only installs it if it
 * is not up yet, and never reconfigures an already-installed bus.
 */

#include "target_input.h"
#include "input_wake.h"

#include <stdbool.h>
#include <stdint.h>

#include <boards/board.h>
#include <driver/gpio.h>
#include <driver/i2c.h>
#include <driver/spi_master.h>
#include <esp_err.h>
#include <esp_log.h>
#include <furi.h>
#include <furi_hal_spi_bus.h>

#define TAG "InputEsp32Div"

#define PCF_I2C_PORT        I2C_NUM_0
#define PCF_I2C_TIMEOUT     pdMS_TO_TICKS(50)

#define INPUT_DEBOUNCE_POLLS 2U
#define INPUT_LONG_PRESS_MS  500U
#define INPUT_REPEAT_MS      150U

typedef enum {
    PcfKeyUp = 0,
    PcfKeyDown,
    PcfKeyLeft,
    PcfKeyRight,
    PcfKeySelect,
    PcfKeyCount,
} PcfKeyId;

typedef struct {
    InputKey key;
    uint8_t bit;
    bool raw_pressed;
    bool debounced_pressed;
    uint8_t debounce_polls;
    uint32_t press_started_at;
    bool long_press_sent;
    uint32_t last_repeat_at;
    bool wait_release; /* key was already held at boot: ignore until released */
} PcfKeyState;

#if defined(BOARD_INPUT_DPAD_ROTATE) && BOARD_INPUT_DPAD_ROTATE
/* Landscape UI with antennas on the LEFT (device rotated 90 deg CCW from the
 * stock portrait frame). Physical PCF bits keep their stock names:
 *   bit7 (toward antennas) points screen-LEFT  -> InputKeyLeft
 *   bit5 (away)            points screen-RIGHT -> InputKeyRight
 *   bit3 (stock left)      points screen-DOWN  -> InputKeyDown
 *   bit4 (stock right)     points screen-UP    -> InputKeyUp
 */
static PcfKeyState keys[PcfKeyCount] = {
    [PcfKeyUp] = {.key = InputKeyLeft, .bit = BOARD_PCF_KEY_UP},
    [PcfKeyDown] = {.key = InputKeyRight, .bit = BOARD_PCF_KEY_DOWN},
    [PcfKeyLeft] = {.key = InputKeyDown, .bit = BOARD_PCF_KEY_LEFT},
    [PcfKeyRight] = {.key = InputKeyUp, .bit = BOARD_PCF_KEY_RIGHT},
    [PcfKeySelect] = {.key = InputKeyOk, .bit = BOARD_PCF_KEY_SELECT},
};
#else
static PcfKeyState keys[PcfKeyCount] = {
    [PcfKeyUp] = {.key = InputKeyUp, .bit = BOARD_PCF_KEY_UP},
    [PcfKeyDown] = {.key = InputKeyDown, .bit = BOARD_PCF_KEY_DOWN},
    [PcfKeyLeft] = {.key = InputKeyLeft, .bit = BOARD_PCF_KEY_LEFT},
    [PcfKeyRight] = {.key = InputKeyRight, .bit = BOARD_PCF_KEY_RIGHT},
    [PcfKeySelect] = {.key = InputKeyOk, .bit = BOARD_PCF_KEY_SELECT},
};
#endif

static bool pcf_ready = false;
static uint32_t pcf_error_log_tick = 0;

static void input_publish_src(
    FuriPubSub* pubsub,
    InputKey key,
    InputType type,
    uint32_t sequence,
    uint32_t source) {
    InputEvent event = {
        .sequence_source = source,
        .sequence_counter = sequence,
        .key = key,
        .type = type,
    };
    furi_pubsub_publish(pubsub, &event);
}

static void input_publish(FuriPubSub* pubsub, InputKey key, InputType type, uint32_t sequence) {
    input_publish_src(pubsub, key, type, sequence, INPUT_SEQUENCE_SOURCE_HARDWARE);
}

static void input_emit_short_src(
    FuriPubSub* pubsub,
    InputKey key,
    uint32_t* sequence_counter,
    uint32_t source) {
    const uint32_t seq = ++(*sequence_counter);
    input_publish_src(pubsub, key, InputTypePress, seq, source);
    input_publish_src(pubsub, key, InputTypeShort, seq, source);
    input_publish_src(pubsub, key, InputTypeRelease, seq, source);
}

static void input_emit_short(FuriPubSub* pubsub, InputKey key, uint32_t* sequence_counter) {
    input_emit_short_src(pubsub, key, sequence_counter, INPUT_SEQUENCE_SOURCE_HARDWARE);
}

/* ---- PCF8574 I2C helpers (legacy driver, same as NFC/touch/power) ---- */

static esp_err_t pcf_i2c_install(void) {
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = BOARD_PIN_PCF_SDA,
        .scl_io_num = BOARD_PIN_PCF_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = BOARD_PCF_I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_param_config(PCF_I2C_PORT, &conf);
    if(err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_param_config failed: %s", esp_err_to_name(err));
        return err;
    }
    err = i2c_driver_install(PCF_I2C_PORT, conf.mode, 0, 0, 0);
    if(err == ESP_FAIL) {
        /* Legacy i2c_driver_install() returns ESP_FAIL (not INVALID_STATE)
         * when the port is already installed — normally by
         * furi_hal_power_init() on the shared QWIIC GPIO8/9 bus. Reuse it. */
        ESP_LOGI(TAG, "I2C port %d already installed, reusing", (int)PCF_I2C_PORT);
        return ESP_OK;
    }
    if(err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "i2c_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }
    return ESP_OK;
}

static esp_err_t pcf_write(uint8_t value) {
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (BOARD_PCF_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd, value, true);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(PCF_I2C_PORT, cmd, PCF_I2C_TIMEOUT);
    i2c_cmd_link_delete(cmd);
    return err;
}

static esp_err_t pcf_read(uint8_t* value) {
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (BOARD_PCF_I2C_ADDR << 1) | I2C_MASTER_READ, true);
    i2c_master_read_byte(cmd, value, I2C_MASTER_NACK);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(PCF_I2C_PORT, cmd, PCF_I2C_TIMEOUT);
    i2c_cmd_link_delete(cmd);
    return err;
}

/* ---- XPT2046 touch on the shared TFT SPI bus (CS=GPIO18, no IRQ) ----
 *
 * Protocol/commands mirror Paul Stoffregen's XPT2046_Touchscreen library
 * (0xB1 Z1, 0xC1 Z2, 0x91 X, 0xD1 Y, threshold z>=300), but with manual CS
 * and the port's global SPI bus mutex so the ILI9341 DMA never overlaps.
 * Gestures: swipe -> arrow, tap -> OK, long press -> Back.
 */
#if defined(BOARD_TOUCH_XPT2046) && BOARD_TOUCH_XPT2046

#define XPT_SPI_CLOCK_HZ       (2 * 1000 * 1000)
#define XPT_SAMPLE_MS          10U
#define XPT_Z_THRESHOLD        300
#define XPT_SWIPE_THRESHOLD    350
#define XPT_TAP_MAX_MOVE       250
#define XPT_TAP_MAX_MS         500U
#define XPT_LONG_PRESS_MS      600U

static spi_device_handle_t touch_spi = NULL;

typedef struct {
    bool active;
    bool gesture_sent;
    bool long_sent;
    uint32_t started_at;
    uint32_t last_sample_at;
    uint16_t start_x, start_y;
    uint16_t last_x, last_y;
} TouchGestureState;

static TouchGestureState touch = {0};

static int16_t xpt_best_two_avg(int16_t a, int16_t b, int16_t c) {
    const int16_t da = a > b ? (int16_t)(a - b) : (int16_t)(b - a);
    const int16_t db = a > c ? (int16_t)(a - c) : (int16_t)(c - a);
    const int16_t dc = b > c ? (int16_t)(b - c) : (int16_t)(c - b);
    if(da <= db && da <= dc) return (int16_t)((a + b) >> 1);
    if(db <= da && db <= dc) return (int16_t)((a + c) >> 1);
    return (int16_t)((b + c) >> 1);
}

static esp_err_t xpt_xfer8(spi_device_handle_t dev, uint8_t tx) {
    spi_transaction_t t = {
        .length = 8,
        .tx_buffer = &tx,
        .rx_buffer = NULL,
    };
    return spi_device_polling_transmit(dev, &t);
}

static uint16_t xpt_xfer16(spi_device_handle_t dev, uint16_t tx) {
    uint8_t txb[2] = {(uint8_t)(tx >> 8), (uint8_t)(tx & 0xFF)};
    uint8_t rxb[2] = {0, 0};
    spi_transaction_t t = {
        .length = 16,
        .tx_buffer = txb,
        .rx_buffer = rxb,
    };
    if(spi_device_polling_transmit(dev, &t) != ESP_OK) return 0;
    return (uint16_t)(((uint16_t)rxb[0] << 8) | rxb[1]);
}

static void xpt2046_init(void) {
#if defined(BOARD_PIN_TOUCH_CS)
    gpio_config_t cs_cfg = {
        .pin_bit_mask = 1ULL << BOARD_PIN_TOUCH_CS,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if(gpio_config(&cs_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "XPT2046 CS GPIO%d config failed", BOARD_PIN_TOUCH_CS);
        return;
    }
    gpio_set_level((gpio_num_t)BOARD_PIN_TOUCH_CS, 1);

    spi_device_interface_config_t devcfg = {
        .mode = 0,
        .clock_speed_hz = XPT_SPI_CLOCK_HZ,
        .spics_io_num = -1, /* manual CS */
        .queue_size = 1,
    };
    esp_err_t err = spi_bus_add_device(BOARD_LCD_SPI_HOST, &devcfg, &touch_spi);
    if(err != ESP_OK) {
        touch_spi = NULL;
        ESP_LOGW(TAG, "XPT2046 spi_bus_add_device failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "XPT2046 on SPI%d CS=GPIO%d", (int)BOARD_LCD_SPI_HOST, BOARD_PIN_TOUCH_CS);
#endif
}

static bool xpt2046_read(uint16_t* x, uint16_t* y) {
    if(!touch_spi) return false;
    if(!furi_hal_spi_bus_lock_timeout(5)) return false;

    gpio_set_level((gpio_num_t)BOARD_PIN_TOUCH_CS, 0);
    xpt_xfer8(touch_spi, 0xB1); /* Z1 */
    int16_t z1 = (int16_t)(xpt_xfer16(touch_spi, 0xC1) >> 3);
    int16_t z = (int16_t)(z1 + 4095);
    int16_t z2 = (int16_t)(xpt_xfer16(touch_spi, 0x91) >> 3);
    z = (int16_t)(z - z2);

    int16_t d[6] = {0, 0, 0, 0, 0, 0};
    if(z >= XPT_Z_THRESHOLD) {
        (void)xpt_xfer16(touch_spi, 0x91); /* dummy X */
        d[0] = (int16_t)(xpt_xfer16(touch_spi, 0xD1) >> 3);
        d[1] = (int16_t)(xpt_xfer16(touch_spi, 0x91) >> 3);
        d[2] = (int16_t)(xpt_xfer16(touch_spi, 0xD1) >> 3);
        d[3] = (int16_t)(xpt_xfer16(touch_spi, 0x91) >> 3);
    }
    d[4] = (int16_t)(xpt_xfer16(touch_spi, 0xD0) >> 3); /* last Y + power down */
    d[5] = (int16_t)(xpt_xfer16(touch_spi, 0x0000) >> 3);
    gpio_set_level((gpio_num_t)BOARD_PIN_TOUCH_CS, 1);
    furi_hal_spi_bus_unlock();

    if(z < XPT_Z_THRESHOLD) return false;
    int16_t rx = xpt_best_two_avg(d[0], d[2], d[4]);
    int16_t ry = xpt_best_two_avg(d[1], d[3], d[5]);
    if(rx <= 0 || ry <= 0 || rx >= 4095 || ry >= 4095) return false;
    *x = (uint16_t)rx;
    *y = (uint16_t)ry;
    return true;
}

static void touch_poll(FuriPubSub* pubsub, uint32_t* sequence_counter, uint32_t now) {
    if(!touch_spi) return;
    if((now - touch.last_sample_at) < furi_ms_to_ticks(XPT_SAMPLE_MS)) return;
    touch.last_sample_at = now;

    uint16_t x = 0, y = 0;
    const bool touched = xpt2046_read(&x, &y);

    if(touched) {
        if(!touch.active) {
            touch.active = true;
            touch.gesture_sent = false;
            touch.long_sent = false;
            touch.started_at = now;
            touch.start_x = x;
            touch.start_y = y;
            touch.last_x = x;
            touch.last_y = y;
            return;
        }
        touch.last_x = x;
        touch.last_y = y;

        int16_t dx = (int16_t)((int32_t)x - (int32_t)touch.start_x);
        int16_t dy = (int16_t)((int32_t)y - (int32_t)touch.start_y);
#if defined(BOARD_TOUCH_SWAP_XY) && BOARD_TOUCH_SWAP_XY
        int16_t tmp = dx;
        dx = dy;
        dy = tmp;
#endif
#if defined(BOARD_TOUCH_INVERT_X) && BOARD_TOUCH_INVERT_X
        dx = (int16_t)-dx;
#endif
#if defined(BOARD_TOUCH_INVERT_Y) && BOARD_TOUCH_INVERT_Y
        dy = (int16_t)-dy;
#endif
        const int16_t adx = dx < 0 ? (int16_t)-dx : dx;
        const int16_t ady = dy < 0 ? (int16_t)-dy : dy;

        if(!touch.gesture_sent && !touch.long_sent &&
           (adx >= XPT_SWIPE_THRESHOLD || ady >= XPT_SWIPE_THRESHOLD)) {
            InputKey key;
            if(adx >= ady) {
                key = dx > 0 ? InputKeyRight : InputKeyLeft;
            } else {
                key = dy > 0 ? InputKeyDown : InputKeyUp;
            }
            input_emit_short_src(pubsub, key, sequence_counter, INPUT_SEQUENCE_SOURCE_TOUCH);
            touch.gesture_sent = true;
        } else if(
            !touch.long_sent && !touch.gesture_sent &&
            (uint32_t)(now - touch.started_at) >= furi_ms_to_ticks(XPT_LONG_PRESS_MS) &&
            adx < XPT_TAP_MAX_MOVE && ady < XPT_TAP_MAX_MOVE) {
            input_emit_short_src(
                pubsub, InputKeyBack, sequence_counter, INPUT_SEQUENCE_SOURCE_TOUCH);
            touch.long_sent = true;
        }
    } else if(touch.active) {
        const int16_t adx = (int16_t)(
            (int32_t)touch.last_x >= (int32_t)touch.start_x ?
                (int32_t)touch.last_x - (int32_t)touch.start_x :
                (int32_t)touch.start_x - (int32_t)touch.last_x);
        const int16_t ady = (int16_t)(
            (int32_t)touch.last_y >= (int32_t)touch.start_y ?
                (int32_t)touch.last_y - (int32_t)touch.start_y :
                (int32_t)touch.start_y - (int32_t)touch.last_y);
        touch.active = false;
        if(!touch.gesture_sent && !touch.long_sent &&
           (uint32_t)(now - touch.started_at) <= furi_ms_to_ticks(XPT_TAP_MAX_MS) &&
           adx < XPT_TAP_MAX_MOVE && ady < XPT_TAP_MAX_MOVE) {
            input_emit_short_src(pubsub, InputKeyOk, sequence_counter, INPUT_SEQUENCE_SOURCE_TOUCH);
        }
    }
}
#endif /* BOARD_TOUCH_XPT2046 */

/* ---- polling ---- */

void target_input_init(void) {
#if defined(BOARD_TOUCH_XPT2046) && BOARD_TOUCH_XPT2046
    xpt2046_init();
#endif
    if(pcf_i2c_install() != ESP_OK) {
        ESP_LOGE(TAG, "PCF8574 I2C bus init failed");
        return;
    }

    /* All pins high = inputs with weak pull-ups (no key pressed). */
    if(pcf_write(0xFF) != ESP_OK) {
        ESP_LOGE(TAG, "PCF8574 0x%02X not responding on GPIO%d/GPIO%d",
                 BOARD_PCF_I2C_ADDR, BOARD_PIN_PCF_SDA, BOARD_PIN_PCF_SCL);
        return;
    }

    uint8_t state = 0xFF;
    if(pcf_read(&state) != ESP_OK) {
        ESP_LOGE(TAG, "PCF8574 read failed at 0x%02X", BOARD_PCF_I2C_ADDR);
        return;
    }

    /* A key already held at boot is ignored until released, so the reset
     * press/power-on state never reaches an app. */
    for(size_t i = 0; i < PcfKeyCount; i++) {
        PcfKeyState* k = &keys[i];
        k->raw_pressed = ((state >> k->bit) & 1U) == 0;
        k->debounced_pressed = k->raw_pressed;
        k->debounce_polls = INPUT_DEBOUNCE_POLLS;
        k->wait_release = k->raw_pressed;
        k->press_started_at = 0;
        k->long_press_sent = false;
        k->last_repeat_at = 0;
    }

    pcf_ready = true;
    ESP_LOGI(TAG, "PCF8574 @0x%02X initialized (UP=%u DOWN=%u LEFT=%u RIGHT=%u SELECT=%u)",
             BOARD_PCF_I2C_ADDR, BOARD_PCF_KEY_UP, BOARD_PCF_KEY_DOWN, BOARD_PCF_KEY_LEFT,
             BOARD_PCF_KEY_RIGHT, BOARD_PCF_KEY_SELECT);
}



static void key_poll(
    PcfKeyState* k,
    FuriPubSub* pubsub,
    uint32_t now,
    uint32_t long_press_ticks,
    uint32_t repeat_ticks,
    uint32_t* sequence_counter) {
    /* Held-down handling: long press and repeat. */
    if(k->debounced_pressed && !k->wait_release) {
        const uint32_t held = now - k->press_started_at;
        if(!k->long_press_sent && held >= long_press_ticks) {
            k->long_press_sent = true;
            k->last_repeat_at = now;
            if(k == &keys[PcfKeySelect]) {
                /* Long SELECT = Back (no dedicated Back key on DIV V2).
                 * Close the Ok press first, then send a full short-Back
                 * sequence, because views handle Back on InputTypeShort. */
                input_publish(pubsub, InputKeyOk, InputTypeRelease, ++(*sequence_counter));
                input_emit_short(pubsub, InputKeyBack, sequence_counter);
            } else {
                input_publish(pubsub, k->key, InputTypeLong, ++(*sequence_counter));
            }
        } else if(k->long_press_sent && k != &keys[PcfKeySelect] &&
                  (now - k->last_repeat_at) >= repeat_ticks) {
            k->last_repeat_at = now;
            input_publish(pubsub, k->key, InputTypeRepeat, ++(*sequence_counter));
        }
    }
}

/**
 * @brief Poll PCF8574 and emit Flipper input events.
 * Called every INPUT_POLL_MS (4 ms) by the input service.
 */
void target_input_poll(FuriPubSub* pubsub, uint32_t* sequence_counter) {
    const uint32_t now = furi_get_tick();
    if(!pcf_ready) {
#if defined(BOARD_TOUCH_XPT2046) && BOARD_TOUCH_XPT2046
        touch_poll(pubsub, sequence_counter, now);
#endif
        return;
    }

    uint8_t raw_state = 0xFF;
    if(pcf_read(&raw_state) != ESP_OK) {
        if(now - pcf_error_log_tick > furi_ms_to_ticks(2000U)) {
            pcf_error_log_tick = now;
            ESP_LOGW(TAG, "PCF8574 read failed at 0x%02X", BOARD_PCF_I2C_ADDR);
        }
#if defined(BOARD_TOUCH_XPT2046) && BOARD_TOUCH_XPT2046
        touch_poll(pubsub, sequence_counter, now);
#endif
        return;
    }

    const uint32_t long_press_ticks = furi_ms_to_ticks(INPUT_LONG_PRESS_MS);
    const uint32_t repeat_ticks = furi_ms_to_ticks(INPUT_REPEAT_MS);

    for(size_t i = 0; i < PcfKeyCount; i++) {
        PcfKeyState* k = &keys[i];
        const bool raw = ((raw_state >> k->bit) & 1U) == 0;

        /* Debounce: raw level must stay stable for INPUT_DEBOUNCE_POLLS polls. */
        if(raw == k->raw_pressed) {
            if(k->debounce_polls < INPUT_DEBOUNCE_POLLS) k->debounce_polls++;
        } else {
            k->raw_pressed = raw;
            k->debounce_polls = 1;
        }

        if(k->debounce_polls < INPUT_DEBOUNCE_POLLS) {
            /* Still debouncing; still service long/repeat for previously stable state. */
            key_poll(k, pubsub, now, long_press_ticks, repeat_ticks, sequence_counter);
            continue;
        }

        if(k->debounced_pressed == k->raw_pressed) {
            key_poll(k, pubsub, now, long_press_ticks, repeat_ticks, sequence_counter);
            continue;
        }

        /* Debounced edge. */
        k->debounced_pressed = k->raw_pressed;

        if(k->debounced_pressed) {
            k->press_started_at = now;
            k->long_press_sent = false;
            k->last_repeat_at = 0;
            if(k->wait_release) {
                /* Held through boot: swallow this press entirely. */
                continue;
            }
            input_publish(pubsub, k->key, InputTypePress, ++(*sequence_counter));
        } else {
            if(k->wait_release) {
                /* Release of a key that was already held at boot. */
                k->wait_release = false;
                continue;
            }
            if(!k->long_press_sent) {
                input_publish(pubsub, k->key, InputTypeShort, ++(*sequence_counter));
                input_publish(pubsub, k->key, InputTypeRelease, ++(*sequence_counter));
            } else if(k != &keys[PcfKeySelect]) {
                input_publish(pubsub, k->key, InputTypeRelease, ++(*sequence_counter));
            }
            /* For long-SELECT -> Back the Release(Back) was already emitted
             * with the synthetic short-Back sequence at the threshold. */
        }
    }

#if defined(BOARD_TOUCH_XPT2046) && BOARD_TOUCH_XPT2046
    touch_poll(pubsub, sequence_counter, now);
#endif
}

/* Light sleep is not used on this target (no cell installed on R1 unit);
 * the weak default in input.c returns false and keeps normal polling. */
