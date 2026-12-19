/**
 * @file esp_lcd_panel_ili9341.h
 * Minimal ILI9341 panel driver for esp_lcd (ESP-IDF 5.x).
 *
 * ESP-IDF's built-in esp_lcd ships panel drivers for ST7789 / NT35510 /
 * SSD1306 only; the ESP32-DIV V2 uses an ILI9341 (240x320, 4-wire SPI). This
 * file implements the same esp_lcd_panel_t interface (reset/init/draw_bitmap/
 * invert_color/mirror/swap_xy/set_gap/disp_on_off/disp_sleep) so
 * furi_hal_display.c can use it unchanged apart from panel creation.
 *
 * Init sequence: standard ILI9341 vendor sequence as used by TFT_eSPI
 * (ILI9341_Init.h) and Adafruit_ILI9341. Keep register values in one place.
 */

#pragma once

#include <esp_err.h>
#include <esp_lcd_panel_dev.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_types.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t esp_lcd_new_panel_ili9341(
    const esp_lcd_panel_io_handle_t io,
    const esp_lcd_panel_dev_config_t* panel_dev_config,
    esp_lcd_panel_handle_t* ret_panel);

#ifdef __cplusplus
}
#endif
