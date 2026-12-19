/**
 * @file esp_lcd_panel_ili9341.c
 * Minimal ILI9341 panel driver implementing esp_lcd_panel_t.
 *
 * Register constants follow the ILI9341 datasheet and the widely used
 * TFT_eSPI / Adafruit_ILI9341 init sequence. The panel is 240x320 portrait
 * native; swap/mirror are applied through MADCTL by the standard esp_lcd
 * callbacks, exactly like the ST7789 driver in ESP-IDF.
 */

#include "esp_lcd_panel_ili9341.h"

#include <stdlib.h>
#include <string.h>
#include <sys/cdefs.h>

#include <driver/gpio.h>
#include <esp_check.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_interface.h>
#include <esp_lcd_panel_commands.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "lcd_panel.ili9341"

static esp_err_t panel_ili9341_del(esp_lcd_panel_t* panel);
static esp_err_t panel_ili9341_reset(esp_lcd_panel_t* panel);
static esp_err_t panel_ili9341_init(esp_lcd_panel_t* panel);
static esp_err_t panel_ili9341_draw_bitmap(
    esp_lcd_panel_t* panel,
    int x_start,
    int y_start,
    int x_end,
    int y_end,
    const void* color_data);
static esp_err_t panel_ili9341_invert_color(esp_lcd_panel_t* panel, bool invert_color_data);
static esp_err_t panel_ili9341_mirror(esp_lcd_panel_t* panel, bool mirror_x, bool mirror_y);
static esp_err_t panel_ili9341_swap_xy(esp_lcd_panel_t* panel, bool swap_axes);
static esp_err_t panel_ili9341_set_gap(esp_lcd_panel_t* panel, int x_gap, int y_gap);
static esp_err_t panel_ili9341_disp_on_off(esp_lcd_panel_t* panel, bool on_off);
static esp_err_t panel_ili9341_sleep(esp_lcd_panel_t* panel, bool sleep);

typedef struct {
    esp_lcd_panel_t base;
    esp_lcd_panel_io_handle_t io;
    int reset_gpio_num;
    bool reset_level;
    int x_gap;
    int y_gap;
    uint8_t fb_bits_per_pixel;
    uint8_t madctl_val; /* current MADCTL value (color order + swap/mirror bits) */
    uint8_t colmod_val; /* COLMOD pixel format */
} ili9341_panel_t;

/* ---- ILI9341 command helpers ---- */

static inline esp_err_t ili_cmd(ili9341_panel_t* p, int cmd, const uint8_t* data, size_t len) {
    return esp_lcd_panel_io_tx_param(p->io, cmd, data, len);
}

static inline esp_err_t ili_madctl(ili9341_panel_t* p) {
    return ili_cmd(p, LCD_CMD_MADCTL, &p->madctl_val, 1);
}

/* Vendor init sequence (TFT_eSPI ILI9341_Init.h, standard module defaults). */
static esp_err_t panel_ili9341_vendor_init(ili9341_panel_t* p) {
    static const uint8_t ef[] = {0x03, 0x80, 0x02};
    static const uint8_t cf[] = {0x00, 0xC1, 0x30};
    static const uint8_t ed[] = {0x64, 0x03, 0x12, 0x81};
    static const uint8_t e8[] = {0x85, 0x00, 0x78};
    static const uint8_t cb[] = {0x39, 0x2C, 0x00, 0x34, 0x02};
    static const uint8_t f7[] = {0x20};
    static const uint8_t ea[] = {0x00, 0x00};
    static const uint8_t c1[] = {0x23};       /* PWCTR1 */
    static const uint8_t c2[] = {0x10};       /* PWCTR2 */
    static const uint8_t c5[] = {0x3E, 0x28}; /* VMCTR1 */
    static const uint8_t c7[] = {0x86};       /* VMCTR2 */
    static const uint8_t b1[] = {0x00, 0x13}; /* frame rate ~100 Hz */
    static const uint8_t b6[] = {0x08, 0x82, 0x27};
    static const uint8_t f2[] = {0x00}; /* 3-gamma disable */
    static const uint8_t gamma_sel[] = {0x01};
    static const uint8_t gmctrp1[] = {
        0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
        0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00};
    static const uint8_t gmctrn1[] = {
        0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
        0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F};

    esp_err_t err = ESP_OK;
    if((err = ili_cmd(p, 0xEF, ef, sizeof(ef))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xCF, cf, sizeof(cf))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xED, ed, sizeof(ed))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xE8, e8, sizeof(e8))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xCB, cb, sizeof(cb))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xF7, f7, sizeof(f7))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xEA, ea, sizeof(ea))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xC0 /* PWCTR1 */, c1, sizeof(c1))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xC1 /* PWCTR2 */, c2, sizeof(c2))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xC5 /* VMCTR1 */, c5, sizeof(c5))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xC7 /* VMCTR2 */, c7, sizeof(c7))) != ESP_OK) return err;
    if((err = ili_madctl(p)) != ESP_OK) return err;
    if((err = ili_cmd(p, LCD_CMD_COLMOD, &p->colmod_val, 1)) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xB1, b1, sizeof(b1))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xB6, b6, sizeof(b6))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xF2, f2, sizeof(f2))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0x26, gamma_sel, sizeof(gamma_sel))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xE0 /* GMCTRP1 */, gmctrp1, sizeof(gmctrp1))) != ESP_OK) return err;
    if((err = ili_cmd(p, 0xE1 /* GMCTRN1 */, gmctrn1, sizeof(gmctrn1))) != ESP_OK) return err;
    if((err = ili_cmd(p, LCD_CMD_SLPOUT, NULL, 0)) != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(120));
    return ili_cmd(p, LCD_CMD_DISPON, NULL, 0);
}

/* ---- esp_lcd_panel_t implementation ---- */

esp_err_t esp_lcd_new_panel_ili9341(
    const esp_lcd_panel_io_handle_t io,
    const esp_lcd_panel_dev_config_t* panel_dev_config,
    esp_lcd_panel_handle_t* ret_panel) {
    esp_err_t ret = ESP_OK;
    ili9341_panel_t* panel = NULL;
    ESP_GOTO_ON_FALSE(io && panel_dev_config && ret_panel, ESP_ERR_INVALID_ARG, err, TAG,
                      "invalid argument");

    panel = calloc(1, sizeof(ili9341_panel_t));
    ESP_GOTO_ON_FALSE(panel, ESP_ERR_NO_MEM, err, TAG, "no mem for ili9341 panel");

    if(panel_dev_config->reset_gpio_num >= 0) {
        gpio_config_t io_conf = {
            .mode = GPIO_MODE_OUTPUT,
            .pin_bit_mask = 1ULL << panel_dev_config->reset_gpio_num,
        };
        ESP_GOTO_ON_ERROR(gpio_config(&io_conf), err, TAG, "configure GPIO for RST line failed");
    }

    switch(panel_dev_config->rgb_ele_order) {
    case LCD_RGB_ELEMENT_ORDER_RGB:
        panel->madctl_val = 0;
        break;
    case LCD_RGB_ELEMENT_ORDER_BGR:
        panel->madctl_val = LCD_CMD_BGR_BIT;
        break;
    default:
        ESP_GOTO_ON_FALSE(false, ESP_ERR_NOT_SUPPORTED, err, TAG, "unsupported RGB element order");
        break;
    }

    switch(panel_dev_config->bits_per_pixel) {
    case 16:
        panel->colmod_val = 0x55; /* RGB565 */
        panel->fb_bits_per_pixel = 16;
        break;
    case 18:
        panel->colmod_val = 0x66; /* RGB666 */
        panel->fb_bits_per_pixel = 24;
        break;
    default:
        ESP_GOTO_ON_FALSE(false, ESP_ERR_NOT_SUPPORTED, err, TAG, "unsupported pixel width");
        break;
    }

    panel->io = io;
    panel->reset_gpio_num = panel_dev_config->reset_gpio_num;
    panel->reset_level = panel_dev_config->flags.reset_active_high;
    panel->base.del = panel_ili9341_del;
    panel->base.reset = panel_ili9341_reset;
    panel->base.init = panel_ili9341_init;
    panel->base.draw_bitmap = panel_ili9341_draw_bitmap;
    panel->base.invert_color = panel_ili9341_invert_color;
    panel->base.set_gap = panel_ili9341_set_gap;
    panel->base.mirror = panel_ili9341_mirror;
    panel->base.swap_xy = panel_ili9341_swap_xy;
    panel->base.disp_on_off = panel_ili9341_disp_on_off;
    panel->base.disp_sleep = panel_ili9341_sleep;
    *ret_panel = &panel->base;
    ESP_LOGD(TAG, "new ili9341 panel @%p", panel);
    return ESP_OK;

err:
    if(panel) {
        if(panel_dev_config && panel_dev_config->reset_gpio_num >= 0) {
            gpio_reset_pin(panel_dev_config->reset_gpio_num);
        }
        free(panel);
    }
    return ret;
}

static esp_err_t panel_ili9341_del(esp_lcd_panel_t* panel) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    if(p->reset_gpio_num >= 0) gpio_reset_pin(p->reset_gpio_num);
    free(p);
    return ESP_OK;
}

static esp_err_t panel_ili9341_reset(esp_lcd_panel_t* panel) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    if(p->reset_gpio_num >= 0) {
        gpio_set_level(p->reset_gpio_num, p->reset_level);
        vTaskDelay(pdMS_TO_TICKS(10));
        gpio_set_level(p->reset_gpio_num, !p->reset_level);
        vTaskDelay(pdMS_TO_TICKS(120)); /* ILI9341 needs >= 120 ms after reset */
    } else {
        ESP_RETURN_ON_ERROR(ili_cmd(p, LCD_CMD_SWRESET, NULL, 0), TAG, "sw reset failed");
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    return ESP_OK;
}

static esp_err_t panel_ili9341_init(esp_lcd_panel_t* panel) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    return panel_ili9341_vendor_init(p);
}

static esp_err_t panel_ili9341_draw_bitmap(
    esp_lcd_panel_t* panel,
    int x_start,
    int y_start,
    int x_end,
    int y_end,
    const void* color_data) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    if(x_start >= x_end || y_start >= y_end) return ESP_OK;

    x_start += p->x_gap;
    x_end += p->x_gap;
    y_start += p->y_gap;
    y_end += p->y_gap;

    uint8_t caset[4] = {
        (uint8_t)((x_start >> 8) & 0xFF),
        (uint8_t)(x_start & 0xFF),
        (uint8_t)(((x_end - 1) >> 8) & 0xFF),
        (uint8_t)((x_end - 1) & 0xFF),
    };
    uint8_t raset[4] = {
        (uint8_t)((y_start >> 8) & 0xFF),
        (uint8_t)(y_start & 0xFF),
        (uint8_t)(((y_end - 1) >> 8) & 0xFF),
        (uint8_t)((y_end - 1) & 0xFF),
    };
    ESP_RETURN_ON_ERROR(ili_cmd(p, LCD_CMD_CASET, caset, sizeof(caset)), TAG, "CASET failed");
    ESP_RETURN_ON_ERROR(ili_cmd(p, LCD_CMD_RASET, raset, sizeof(raset)), TAG, "RASET failed");

    size_t len = (size_t)(x_end - x_start) * (size_t)(y_end - y_start) *
                 p->fb_bits_per_pixel / 8U;
    ESP_RETURN_ON_ERROR(
        esp_lcd_panel_io_tx_color(p->io, LCD_CMD_RAMWR, color_data, len),
        TAG,
        "tx color failed");
    return ESP_OK;
}

static esp_err_t panel_ili9341_invert_color(esp_lcd_panel_t* panel, bool invert_color_data) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    return ili_cmd(p, invert_color_data ? LCD_CMD_INVON : LCD_CMD_INVOFF, NULL, 0);
}

static esp_err_t panel_ili9341_mirror(esp_lcd_panel_t* panel, bool mirror_x, bool mirror_y) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    if(mirror_x) {
        p->madctl_val |= LCD_CMD_MX_BIT;
    } else {
        p->madctl_val &= (uint8_t)~LCD_CMD_MX_BIT;
    }
    if(mirror_y) {
        p->madctl_val |= LCD_CMD_MY_BIT;
    } else {
        p->madctl_val &= (uint8_t)~LCD_CMD_MY_BIT;
    }
    return ili_madctl(p);
}

static esp_err_t panel_ili9341_swap_xy(esp_lcd_panel_t* panel, bool swap_axes) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    if(swap_axes) {
        p->madctl_val |= LCD_CMD_MV_BIT;
    } else {
        p->madctl_val &= (uint8_t)~LCD_CMD_MV_BIT;
    }
    return ili_madctl(p);
}

static esp_err_t panel_ili9341_set_gap(esp_lcd_panel_t* panel, int x_gap, int y_gap) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    p->x_gap = x_gap;
    p->y_gap = y_gap;
    return ESP_OK;
}

static esp_err_t panel_ili9341_disp_on_off(esp_lcd_panel_t* panel, bool on_off) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    return ili_cmd(p, on_off ? LCD_CMD_DISPON : LCD_CMD_DISPOFF, NULL, 0);
}

static esp_err_t panel_ili9341_sleep(esp_lcd_panel_t* panel, bool sleep) {
    ili9341_panel_t* p = __containerof(panel, ili9341_panel_t, base);
    esp_err_t err = ili_cmd(p, sleep ? LCD_CMD_SLPIN : LCD_CMD_SLPOUT, NULL, 0);
    if(err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(sleep ? 5 : 120));
    return ESP_OK;
}
