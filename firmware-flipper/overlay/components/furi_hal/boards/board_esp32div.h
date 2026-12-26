/**
 * @file board_esp32div.h
 * Board definition: ESP32-DIV V2.0 (cifertech ESP32-DIV V2 / SILENTFOX v1.9.x hardware)
 *
 * MCU:      ESP32-S3-WROOM-1U-N16 (16 MB flash, NO PSRAM)
 * Display:  ILI9341 240x320 RGB565 via SPI2, landscape with antennas on the
 *           LEFT (device rotated 90 deg CCW from stock portrait): equivalent
 *           to stock/ TFT_eSPI rotation 3 = MADCTL MV | MX | MY | BGR (0xE8).
 *           UI 128x64 aspect-fits to 312x156 centered on the 320x240 frame.
 * Touch:    XPT2046 (shared TFT SPI, CS=18) -- NOT YET DRIVEN, see board flags
 * Input:    PCF8574 I2C expander (SDA=8, SCL=9, addr 0x20), 5 keys:
 *           UP=bit7 DOWN=bit5 LEFT=bit3 RIGHT=bit4 SELECT=bit6 (active low).
 *           No dedicated BACK key: long-press SELECT emits Back in target_input.c.
 * Storage:  microSD on SPI3 (SCK=12 MISO=13 MOSI=11 CS=10, CD=38),
 *           shared with CC1101 and NRF24 #1; IDF SDSPI mounts/runs at 20 MHz
 *           on V2 (see docs/evidence/2026-12-19-flipper-sd-20mhz.md).
 * Sub-GHz:  CC1101 on SPI3 (GDO0=6, GDO2=3), no band-switch pins.
 * 2.4 GHz:  NRF24L01 #1 only (CE=15 CSN=4). #2 (47/48, weak TX, GPS conflict)
 *           and #3 (14/21, IR conflict) are not driven by this target.
 * IR:       TX=14, RX=21 via RMT.
 * LED:      WS2812 x4 chain on GPIO1 (all four RGB pixels driven).
 * Power:    IP5306 + CP2102 USB-UART on one USB-C (no battery fitted on R1).
 *           No fuel gauge/ADC wired
 *           (BATTERY_ADC=-1 in stock V2 source; R1 unit has no cell).
 * USB:      Second USB-C is the ESP32-S3 native USB (GPIO19/20): enumerates
 *           as USB-Serial-JTAG 303a:1001 at boot; sending "qflipper\n" over
 *           it starts the qFlipper bridge (TinyUSB composite 0483:5740
 *           HID+CDC+MSC) and full protobuf RPC.
 * NFC/LF:   absent on the stock shield (PN532/ST25R3916/RDM6300 can be added
 *           externally later; BOARD_HAS_NFC/RFID stay 0 until wired).
 */

#pragma once

#include <stdint.h>

/* ---- Board metadata ---- */
#define BOARD_NAME        "ESP32-DIV V2"
#define BOARD_ID          "esp32div"
#define BOARD_TARGET      "esp32s3"

/* Real 4-way D-pad + OK: disable the encoder-style Left/Right -> Up/Down remap
 * in the GUI. (Back is synthesised by long-press SELECT in target_input.c.) */
#define BOARD_INPUT_DPAD  1

/* ---- Hardware button / boot pin ----
 * NOTE: GPIO0 is the TFT reset line in the stock DIV V2 wiring (TFT_RST=0 in
 * the upstream platformio.ini), NOT a physical BOOT/OK button. It is kept
 * here only because the power HAL expects the macro; deep-sleep wake/power-off
 * are not usable until this pin conflict is resolved. */
#define BOARD_PIN_BUTTON_BOOT   0
#define BOARD_PIN_BATTERY_ADC   UINT16_MAX /* no battery divider on V2 */

/* ---- LCD: ILI9341 240x320 via SPI2 (landscape, antennas on LEFT) ---- */
#define BOARD_DISPLAY_ILI9341   1
/* Small DMA stripe: saves ~15 KB internal heap vs the 32-line default on a
 * no-PSRAM board (320 * 8 * 2 = 5,120 B instead of 20,480 B). */
#define BOARD_DISPLAY_STRIPE_HEIGHT 8
#define BOARD_PIN_LCD_MOSI      35
#define BOARD_PIN_LCD_SCLK      36
#define BOARD_PIN_LCD_MISO      37
#define BOARD_PIN_LCD_SPI_MISO  37 /* display bus MISO (shared with XPT2046) */
#define BOARD_PIN_LCD_CS        17
#define BOARD_PIN_LCD_DC        16
#define BOARD_PIN_LCD_RST       0  /* stock config TFT_RST=0 */
#define BOARD_PIN_LCD_BL        7

/* ---- LCD Display Configuration ----
 * User orientation (2026-12-19): hold the device horizontally with the
 * antennas on the LEFT (D-pad on the right) — that is 90 deg CCW from the
 * stock portrait pose. Relative to stock TFT_ROTATION=2 (MADCTL MY | BGR),
 * this is TFT_eSPI rotation 3: MV | MX | MY | BGR = 0xE8, H/V = 320x240.
 * BGR is mandatory on this panel (RGB swaps R/B: orange shows up blue). */
#define BOARD_LCD_H_RES         320 /* landscape width  (antennas left) */
#define BOARD_LCD_V_RES         240 /* landscape height */
#define BOARD_LCD_SPI_HOST      SPI2_HOST
#define BOARD_LCD_SPI_FREQ_HZ   (20 * 1000 * 1000)
#define BOARD_LCD_CMD_BITS      8
#define BOARD_LCD_PARAM_BITS    8
#define BOARD_LCD_SWAP_XY       true
#define BOARD_LCD_MIRROR_X      true
#define BOARD_LCD_MIRROR_Y      true
#define BOARD_LCD_INVERT_COLOR  false
#define BOARD_LCD_GAP_X         0
#define BOARD_LCD_GAP_Y         0
#define BOARD_LCD_BL_ACTIVE_LOW false
#define BOARD_LCD_COLOR_ORDER_BGR true

/* Flipper framebuffer -> RGB565 (byte-swapped for SPI byte order) */
/* No PSRAM: SD dolphin animations load every frame into heap. Large L1/L2/L3
 * animations cost 10-50 KiB; cap the frame RAM so a random pick cannot starve
 * BLE/GUI/RPC. Oversize animations fail the load and the animation manager
 * falls back to the built-in flash-resident animation. */
#define BOARD_ANIMATION_FRAME_RAM_BUDGET (4096U)

/* No PSRAM: the Bluedroid controller + serial profile hold ~56 KiB of heap.
 * Default Bluetooth OFF at first boot so GUI apps + USB RPC have room; the
 * lock-menu "Enable Bluetooth" toggle starts the stack on demand (saved to
 * /int/.bt.settings, so a later boot with enabled=true starts it as before). */
#define BOARD_BT_DEFAULT_DISABLED 1






#define BOARD_LCD_FG_COLOR      0xA0FD
#define BOARD_LCD_BG_COLOR      0x0000

/* ---- SD Card: dedicated SPI3 host, shared pins with CC1101/NRF24 ---- */
#define BOARD_HAS_SD            1
#define BOARD_HAS_SD_CARD       1
#define BOARD_SD_BUS_NOT_SHARED 1
#define BOARD_PIN_SD_CS         10
#define BOARD_PIN_SD_MISO       13 /* compatibility / shared-bus MISO */
#define BOARD_PIN_SD_MISO2      13 /* dedicated-bus MISO (SD_BUS_NOT_SHARED) */
#define BOARD_PIN_SD_MOSI       11
#define BOARD_PIN_SD_SCK        12
#define BOARD_SD_SPI_HOST       SPI3_HOST
/* Stock/Arduino 4 MHz was reported failing on R1 (2026-12-05); the Flipper
 * port's IDF SDSPI driver mounts and runs reliably at 20 MHz on the same
 * SC16G card (2026-12-19, see docs/evidence/2026-12-19-flipper-sd-20mhz.md). */
#define BOARD_SD_SPI_FREQ_KHZ   20000

/* ---- SubGHz / CC1101 (shared SPI3 with SD + NRF24 #1) ---- */
#define BOARD_PIN_CC1101_SCK    12
#define BOARD_PIN_CC1101_MISO   13
#define BOARD_PIN_CC1101_MOSI   11
#define BOARD_PIN_CC1101_CSN    5
#define BOARD_PIN_CC1101_GDO0   6
#define BOARD_PIN_CC1101_GDO2   3
#define BOARD_PIN_CC1101_SW0    UINT16_MAX /* no band-switch GPIO on stock module */
#define BOARD_PIN_CC1101_SW1    UINT16_MAX
/* CC1101/NRF24/SD share SPI3_HOST (not the LCD's SPI2_HOST). furi_hal_spi.c
 * honours BOARD_SUBGHZ_SPI_HOST for the hardware host selection. */
#define BOARD_CC1101_SPI_SHARED 0
#define BOARD_SUBGHZ_SPI_HOST   SPI3_HOST

/* ---- NRF24L01 #1 (CE=15 / CSN=4); #2/#3 share SPI3 and must be deselected ---- */
#define BOARD_HAS_NRF24         1
#define BOARD_PIN_NRF24_SCK     12
#define BOARD_PIN_NRF24_MISO    13
#define BOARD_PIN_NRF24_MOSI    11
#define BOARD_PIN_NRF24_CSN     4
#define BOARD_PIN_NRF24_CE      15
/* Stock 3x NRF24 shield also has #2 (CE47/CSN48) and #3 (CE14/CSN21). If their
 * CSN inputs float low they answer SPI3 and corrupt MISO (#1 probe fails with
 * RF_CH readback mismatch). Drive them deselected while the NRF24 app runs.
 * #3's pins are shared with IR TX14/RX21, so they are restored after exit. */
#define BOARD_NRF24_EXTRA_DESELECT 1
#define BOARD_PIN_NRF24_CSN2    48
#define BOARD_PIN_NRF24_CE2     47
#define BOARD_PIN_NRF24_CSN3    21
#define BOARD_PIN_NRF24_CE3     14

/* ---- Infrared (RMT) ---- */
#define BOARD_PIN_IR_TX         14
#define BOARD_PIN_IR_RX         21
#define BOARD_HAS_IR            1
#define BOARD_HAS_IR_TX         1
#define BOARD_HAS_IR_RX         1

/* ---- PCF8574 key expander on I2C0 (SDA=8, SCL=9, addr 0x20) ----
 * Physical bit positions match upstream DIV V2 shared.h in the STOCK portrait
 * frame: bit7 = arm toward antennas, bit5 = away from antennas, bit3 = stock
 * left, bit4 = stock right, bit6 = SELECT; pressed reads 0.
 * Because the UI/panel is now landscape with antennas on the LEFT (device
 * rotated 90 deg CCW), target_input.c rotates the logical directions:
 *   physical bit7 (toward antennas) -> InputKeyLeft
 *   physical bit5 (away)            -> InputKeyRight
 *   physical bit3 (stock left)      -> InputKeyDown
 *   physical bit4 (stock right)     -> InputKeyUp */
#define BOARD_PIN_PCF_SDA       8
#define BOARD_PIN_PCF_SCL       9
#define BOARD_PCF_I2C_ADDR      0x20
#define BOARD_PCF_I2C_FREQ_HZ   100000
#define BOARD_PCF_KEY_UP        7
#define BOARD_PCF_KEY_DOWN      5
#define BOARD_PCF_KEY_LEFT      3
#define BOARD_PCF_KEY_RIGHT     4
#define BOARD_PCF_KEY_SELECT    6
#define BOARD_INPUT_DPAD_ROTATE 1 /* 1 = landscape, antennas on the left */

/* External / Qwiic I2C bus is the same PCF8574 bus (GPIO8/9). The power HAL
 * installs I2C_NUM_0 on these pins at boot; target_input.c reuses it. */
#define BOARD_PIN_QWIIC_SDA     8
#define BOARD_PIN_QWIIC_SCL     9
#define I2C_SDA_GPIO            BOARD_PIN_QWIIC_SDA
#define I2C_SCL_GPIO            BOARD_PIN_QWIIC_SCL

/* ---- Encoder -- NOT PRESENT ---- */
#define BOARD_PIN_ENCODER_A     UINT16_MAX
#define BOARD_PIN_ENCODER_B     UINT16_MAX
#define BOARD_PIN_ENCODER_BTN   UINT16_MAX
#define BOARD_PIN_BUTTON_KEY    UINT16_MAX
#define BOARD_HAS_ENCODER       0

/* ---- Touch XPT2046 (shared TFT SPI2, CS=18, no IRQ) ----
 * The port's furi_hal_touch HAL only knows I2C capacitive controllers
 * (CST816S / AXS5106L), so the XPT2046 is driven directly by
 * targets/esp32div/target_input.c: swipe -> arrow, tap -> OK, long press -> Back.
 * BOARD_HAS_TOUCH stays 0 so no I2C touch path is enabled. Raw-axis mapping
 * below is a first guess; verify/adjust on hardware (M1/M4). */
#define BOARD_TOUCH_XPT2046     1
#define BOARD_PIN_TOUCH_CS      18
#define BOARD_PIN_TOUCH_SCL     UINT16_MAX
#define BOARD_PIN_TOUCH_SDA     UINT16_MAX
#define BOARD_PIN_TOUCH_RST     UINT16_MAX
#define BOARD_PIN_TOUCH_INT     UINT16_MAX
#define BOARD_TOUCH_I2C_ADDR    0x00
#define BOARD_TOUCH_I2C_PORT    I2C_NUM_0
#define BOARD_TOUCH_I2C_FREQ_HZ 0
#define BOARD_TOUCH_I2C_TIMEOUT 0
#define BOARD_HAS_TOUCH         0
/* Raw XPT2046 axis -> landscape UI direction mapping (still TODO device
 * verify; rotated to match antennas-left landscape assuming raw axes were
 * aligned with stock portrait: UI x = raw y, UI y = -raw x). */
#define BOARD_TOUCH_SWAP_XY     1
#define BOARD_TOUCH_INVERT_X    0
#define BOARD_TOUCH_INVERT_Y    1

/* ---- Power enable -- NOT PRESENT ---- */
#define BOARD_PIN_PWR_EN        UINT16_MAX

/* ---- Speaker / microphones -- NOT PRESENT (no I2S codec on V2) ---- */
#define BOARD_HAS_SPEAKER       0
#define BOARD_PIN_SPEAKER_BCLK  -1
#define BOARD_PIN_SPEAKER_WCLK  -1
#define BOARD_PIN_SPEAKER_DOUT  -1
#define BOARD_HAS_MIC           0
#define BOARD_PIN_MIC_DATA      -1
#define BOARD_PIN_MIC_CLK       -1

/* ---- Passive buzzer on GPIO2 (LEDC PWM via furi_hal_speaker) ----
 * Stock V2 shares GPIO2 between the buzzer and an optional battery divider;
 * BATTERY_ADC is unused here (no cell fitted on R1), so the pin is free for
 * Flipper notification/key tones. If a unit has no buzzer this pin is simply
 * silent. */
#define BOARD_PIN_BUZZER        2
#define BOARD_HAS_BUZZER        1

/* ---- WS2812 RGB LED chain (4 LEDs on GPIO1) ---- */
#define BOARD_PIN_WS2812_DATA   1
#define BOARD_WS2812_LED_COUNT  4
#define BOARD_HAS_RGB_LED       1
#define BOARD_HAS_VIBRO         0

/* ---- RFID / RDM6300 UART (125 kHz read-only) -- NOT PRESENT ---- */
#define BOARD_PIN_RFID_RX       UINT16_MAX
#define BOARD_PIN_RFID_TX       UINT16_MAX
#define BOARD_RFID_UART_NUM     1
#define BOARD_HAS_RFID          0

/* ---- NFC -- NOT PRESENT on stock shield (add PN532/ST25R3916 later) ---- */
#define BOARD_HAS_NFC           0

/* ---- Feature flags ---- */
/* No cell / fuel gauge / charger IC is driven on the stock DIV V2 shield:
 * fakes such as "Battery 100%", Battery Info, Limit Charge and the Battery
 * Icon setting must not be exposed in the UI. */
#define BOARD_HAS_BATTERY       0
/* Hardware WiFi exists, but the no-PSRAM build excludes the wlan app
 * (Marauder/WebFS); the desktop lock menu must not offer Web-Filesystem
 * when "wlan" is not compiled in. */
#define BOARD_HAS_WLAN_APP      1
/* No PSRAM: wlan app runs in a trimmed mode (lazy views, smaller buffers). */
#define BOARD_WLAN_NO_PSRAM     1
#define BOARD_HAS_BLE           1
#define BOARD_HAS_SUBGHZ        1
#define BOARD_HAS_IMU           0
#define BOARD_HAS_USB_UART_BRIDGE 0
#define BOARD_USB_UART_RTS_GPIO -1
#define BOARD_USB_UART_DTR_GPIO -1
#define BOARD_USB_UART_DE_RE_GPIO -1

/* ---- Power ICs -- IP5306 is not driven by the port's BQ HAL yet.
 * No cell is installed on the R1 unit (battery=unsupported). Keep the BQ
 * probes away from real addresses and let the power HAL report USB power. ---- */
#define BOARD_POWER_SKIP_I2C   1
#define BQ27220_ADDR            0x00
#define BQ25896_CHARGE_LIMIT    1280
#define HIGH_DRAIN_CURRENT_THRESHOLD (-200)
#define FURI_HAL_POWER_VIRTUAL_CAPACITY_MAH (1300U)
