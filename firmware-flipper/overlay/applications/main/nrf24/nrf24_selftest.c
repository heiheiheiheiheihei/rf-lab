/* NRF24 onboard over-the-air loopback self-test (ESP32-DIV 3x shield).
 *
 * Triggered by launching the nrf24 app with args "selftest" (RPC app_start).
 * Probes all three modules, then runs #3 <-> #2 packet tests on channel 76,
 * 1 Mbps, PA_MIN (the configuration that worked in the legacy RF-Lab bring-up:
 * #3 TX/RX healthy, #2 RX healthy / TX weak). Logs results to UART0.
 * Returns 0 if both directions delivered at least one matching payload. */
#include "nrf24_hw.h"
#include <boards/board.h>

#if defined(BOARD_NRF24_EXTRA_DESELECT) && BOARD_NRF24_EXTRA_DESELECT

#include <furi.h>
#include <notification/hw_feedback.h>
#include <furi_hal_gpio.h>
#include <furi_hal_spi.h>
#include <furi_hal_spi_bus.h>
#include <esp_rom_sys.h>
#include <string.h>

#define ST_TAG "Nrf24ST"

#define R_CONFIG       0x00
#define R_EN_AA        0x01
#define R_EN_RXADDR    0x02
#define R_SETUP_AW     0x03
#define R_SETUP_RETR   0x04
#define R_RF_CH        0x05
#define R_RF_SETUP     0x06
#define R_STATUS       0x07
#define R_RPD          0x09
#define R_RX_ADDR_P0   0x0A
#define R_TX_ADDR      0x10
#define R_RX_PW_P0     0x11
#define R_FIFO_STATUS  0x17
#define R_DYNPD        0x1C
#define R_FEATURE      0x1D

#define C_W_REGISTER   0x20
#define C_R_REGISTER   0x00
#define C_R_RX_PAYLOAD 0x61
#define C_W_TX_PAYLOAD 0xA0
#define C_FLUSH_TX     0xE1
#define C_FLUSH_RX     0xE2

#define ST_RX_DR       0x40
#define ST_TX_DS       0x20
#define ST_MAX_RT      0x10
#define ST_FIFO_RX_EMPTY 0x01

extern FuriHalSpiBusHandle furi_hal_spi_bus_handle_nrf24_2;
extern FuriHalSpiBusHandle furi_hal_spi_bus_handle_nrf24_3;

typedef struct {
    const FuriHalSpiBusHandle* spi;
    const GpioPin* ce;
    const char* name;
} StDev;

static const GpioPin st_ce1 = {.port = NULL, .pin = BOARD_PIN_NRF24_CE};
static const GpioPin st_ce2 = {.port = NULL, .pin = BOARD_PIN_NRF24_CE2};
static const GpioPin st_ce3 = {.port = NULL, .pin = BOARD_PIN_NRF24_CE3};

static void st_wreg(const StDev* d, uint8_t reg, uint8_t val) {
    furi_hal_spi_acquire(d->spi);
    uint8_t tx[2] = {(uint8_t)(C_W_REGISTER | (reg & 0x1F)), val};
    furi_hal_spi_bus_tx(d->spi, tx, sizeof(tx), 100);
    furi_hal_spi_release(d->spi);
}

static uint8_t st_rreg(const StDev* d, uint8_t reg) {
    furi_hal_spi_acquire(d->spi);
    uint8_t tx[2] = {(uint8_t)(C_R_REGISTER | (reg & 0x1F)), 0xFF};
    uint8_t rx[2] = {0};
    furi_hal_spi_bus_trx(d->spi, tx, rx, sizeof(tx), 100);
    furi_hal_spi_release(d->spi);
    return rx[1];
}

static void st_wbuf(const StDev* d, uint8_t reg, const uint8_t* data, uint8_t len) {
    if(len > 32) len = 32;
    uint8_t tx[1 + 32];
    tx[0] = (uint8_t)(C_W_REGISTER | (reg & 0x1F));
    memcpy(&tx[1], data, len);
    furi_hal_spi_acquire(d->spi);
    furi_hal_spi_bus_tx(d->spi, tx, (size_t)1 + len, 100);
    furi_hal_spi_release(d->spi);
}

static void st_cmd(const StDev* d, uint8_t cmd) {
    furi_hal_spi_acquire(d->spi);
    furi_hal_spi_bus_tx(d->spi, &cmd, 1, 100);
    furi_hal_spi_release(d->spi);
}

static void st_read_payload(const StDev* d, uint8_t* out, uint8_t len) {
    if(len > 32) len = 32;
    uint8_t tx[1 + 32];
    uint8_t rx[1 + 32];
    tx[0] = C_R_RX_PAYLOAD;
    memset(&tx[1], 0xFF, len);
    furi_hal_spi_acquire(d->spi);
    furi_hal_spi_bus_trx(d->spi, tx, rx, (size_t)1 + len, 100);
    furi_hal_spi_release(d->spi);
    memcpy(out, &rx[1], len);
}

static void st_write_payload(const StDev* d, const uint8_t* payload, uint8_t len) {
    if(len > 32) len = 32;
    uint8_t tx[1 + 32];
    tx[0] = C_W_TX_PAYLOAD;
    memcpy(&tx[1], payload, len);
    furi_hal_spi_acquire(d->spi);
    furi_hal_spi_bus_tx(d->spi, tx, (size_t)1 + len, 100);
    furi_hal_spi_release(d->spi);
}

static bool st_probe(const StDev* d) {
    st_wreg(d, R_CONFIG, 0x02); /* PWR_UP */
    esp_rom_delay_us(5000);
    st_wreg(d, R_RF_CH, 0x55);
    uint8_t a = st_rreg(d, R_RF_CH);
    st_wreg(d, R_RF_CH, 0x2A);
    uint8_t b = st_rreg(d, R_RF_CH);
    st_wreg(d, R_CONFIG, 0x00);
    FURI_LOG_I(ST_TAG, "probe %s: 0x55->0x%02X 0x2A->0x%02X", d->name, a, b);
    return a == 0x55 && b == 0x2A;
}

static void st_common_regs(
    const StDev* d,
    uint8_t ch,
    const uint8_t addr[5],
    uint8_t rf_setup,
    bool aa_crc) {
    st_wreg(d, R_EN_AA, aa_crc ? 0x01 : 0x00);
    st_wreg(d, R_EN_RXADDR, 0x01);
    st_wreg(d, R_SETUP_AW, 0x03); /* 5-byte addr */
    st_wreg(d, R_SETUP_RETR, aa_crc ? 0x13 : 0x00);
    st_wreg(d, R_RF_CH, ch);
    st_wreg(d, R_RF_SETUP, rf_setup);
    st_wreg(d, R_DYNPD, 0x00);
    st_wreg(d, R_FEATURE, 0x00);
    st_wbuf(d, R_RX_ADDR_P0, addr, 5);
    st_wbuf(d, R_TX_ADDR, addr, 5);
    st_wreg(d, R_RX_PW_P0, 32);
    st_wreg(d, R_STATUS, ST_RX_DR | ST_TX_DS | ST_MAX_RT);
}

static void st_rx_setup(
    const StDev* d,
    uint8_t ch,
    const uint8_t addr[5],
    uint8_t rf_setup,
    bool aa_crc) {
    furi_hal_gpio_write(d->ce, false);
    st_wreg(d, R_CONFIG, 0x02); /* PWR_UP */
    st_common_regs(d, ch, addr, rf_setup, aa_crc);
    st_cmd(d, C_FLUSH_RX);
    st_wreg(d, R_STATUS, ST_RX_DR | ST_TX_DS | ST_MAX_RT);
    st_wreg(d, R_CONFIG, aa_crc ? 0x0F : 0x03); /* PWR_UP | PRIM_RX (+CRC|CRCO) */
    esp_rom_delay_us(2000);
    furi_hal_gpio_write(d->ce, true);
    esp_rom_delay_us(200);
}

/* One packet TX; returns true if TX_DS set (with AA also means ACK received). */
static bool st_tx_one(
    const StDev* d,
    uint8_t ch,
    const uint8_t addr[5],
    const uint8_t* payload,
    uint8_t rf_setup,
    bool aa_crc) {
    furi_hal_gpio_write(d->ce, false);
    st_wreg(d, R_CONFIG, aa_crc ? 0x0E : 0x02); /* PWR_UP, TX (+CRC|CRCO) */
    st_common_regs(d, ch, addr, rf_setup, aa_crc);
    st_cmd(d, C_FLUSH_TX);
    st_wreg(d, R_STATUS, ST_RX_DR | ST_TX_DS | ST_MAX_RT);
    esp_rom_delay_us(2000);
    st_write_payload(d, payload, 32);

    furi_hal_gpio_write(d->ce, true);
    esp_rom_delay_us(20);
    uint8_t st = 0;
    for(int i = 0; i < 2000; i++) {
        st = st_rreg(d, R_STATUS);
        if(st & (ST_TX_DS | ST_MAX_RT)) break;
        esp_rom_delay_us(10);
    }
    furi_hal_gpio_write(d->ce, false);
    st_wreg(d, R_STATUS, ST_RX_DR | ST_TX_DS | ST_MAX_RT);
    return (st & ST_TX_DS) != 0;
}

/* Send `attempts` unique 32-byte payloads TX->RX and count delivered bytes.
 * RX is reconfigured once and stays in PRIM_RX while TX re-enters TX mode for
 * each packet (the two chips are independent). */
static int st_link_count(
    const StDev* tx,
    const StDev* rx,
    uint8_t ch,
    uint8_t rf_setup,
    bool aa_crc,
    int attempts,
    const char* label) {
    const uint8_t addr[5] = {0xE7, 0xE7, 0xE7, 0xE7, 0xE7};
    uint8_t payload[32];
    uint8_t recv[32];

    st_rx_setup(rx, ch, addr, rf_setup, aa_crc);
    int tx_ds = 0;
    int rx_pkts = 0;
    int matched = 0;

    for(int n = 0; n < attempts; n++) {
        for(uint8_t i = 0; i < 32; i++) payload[i] = (uint8_t)(0x10 + n + i * 7);
        memset(recv, 0, sizeof(recv));

        if(st_tx_one(tx, ch, addr, payload, rf_setup, aa_crc)) tx_ds++;
        hw_feedback_event(HwFeedbackEventTx, HW_FEEDBACK_RSSI_INVALID);

        bool got = false;
        for(int i = 0; i < 300; i++) {
            uint8_t st = st_rreg(rx, R_STATUS);
            uint8_t fifo = st_rreg(rx, R_FIFO_STATUS);
            if((st & ST_RX_DR) || !(fifo & ST_FIFO_RX_EMPTY)) {
                got = true;
                break;
            }
            esp_rom_delay_us(10);
        }
        if(got) {
            rx_pkts++;
            st_read_payload(rx, recv, 32);
            if(memcmp(recv, payload, 32) == 0) matched++;
            hw_feedback_event(HwFeedbackEventRx, HW_FEEDBACK_RSSI_INVALID);
            st_wreg(rx, R_STATUS, ST_RX_DR | ST_TX_DS | ST_MAX_RT);
            st_cmd(rx, C_FLUSH_RX);
        }
        esp_rom_delay_us(500);
    }

    furi_hal_gpio_write(rx->ce, false);
    furi_hal_gpio_write(tx->ce, false);
    st_wreg(rx, R_CONFIG, 0x00);
    st_wreg(tx, R_CONFIG, 0x00);

    FURI_LOG_I(
        ST_TAG,
        "%s ch=%u 1Mbps rf_setup=0x%02X aa_crc=%d: tx_ds=%d/%d rx=%d/%d match=%d",
        label,
        ch,
        rf_setup,
        aa_crc,
        tx_ds,
        attempts,
        rx_pkts,
        attempts,
        matched);
    return matched;
}

int nrf24_selftest_run(void) {
    const StDev d1 = {&furi_hal_spi_bus_handle_nrf24, &st_ce1, "#1"};
    const StDev d2 = {&furi_hal_spi_bus_handle_nrf24_2, &st_ce2, "#2"};
    const StDev d3 = {&furi_hal_spi_bus_handle_nrf24_3, &st_ce3, "#3"};

    FURI_LOG_I(ST_TAG, "begin (ch=76, 1Mbps, 32-byte payload, PA_MIN)");
    bool p1 = st_probe(&d1);
    bool p2 = st_probe(&d2);
    /* SPI3 has 3 CS slots; SD + #1 + #2 fill them, so release #1's device
     * before adding #3. (#1 RF link was already reported unusable in the
     * legacy bring-up; this test targets the known-good #2/#3 pair.) */
    furi_hal_spi_bus_handle_deinit(&furi_hal_spi_bus_handle_nrf24);
    bool p3 = st_probe(&d3);
    if(!p2 || !p3) {
        FURI_LOG_E(ST_TAG, "result FAIL (probe #1=%d #2=%d #3=%d)", p1, p2, p3);
        return 1;
    }

    const uint8_t ch = 76;
    const int attempts = 20;
    /* PA_MIN (-18 dBm) = RF_PWR 00, 1 Mbps = RF_DR_HIGH 0 */
    const uint8_t rf_min = 0x00;
    /* PA_MAX (0 dBm) = RF_PWR 11, 1 Mbps */
    const uint8_t rf_max = 0x06;

    int m32_aa = st_link_count(&d3, &d2, ch, rf_min, true, attempts, "TX#3->RX#2");
    int m23_aa = st_link_count(&d2, &d3, ch, rf_min, true, attempts, "TX#2->RX#3");
    int m32_no = st_link_count(&d3, &d2, ch, rf_min, false, attempts, "TX#3->RX#2(noAA)");
    int m23_no = st_link_count(&d2, &d3, ch, rf_min, false, attempts, "TX#2->RX#3(noAA)");
    if(m32_aa == 0 || m23_aa == 0) {
        /* Legacy bring-up saw PA_MAX saturate the adjacent modules; also try
         * PA_MAX once for completeness. */
        (void)rf_max;
        int m32_max = st_link_count(&d3, &d2, ch, rf_max, true, attempts, "TX#3->RX#2(max)");
        int m23_max = st_link_count(&d2, &d3, ch, rf_max, true, attempts, "TX#2->RX#3(max)");
        (void)m32_max;
        (void)m23_max;
    }

    bool pass = (m32_aa + m32_no > 0) && (m23_aa + m23_no > 0);
    FURI_LOG_I(
        ST_TAG,
        "result %s (probes=%d%d%d 3->2=%d/%d 2->3=%d/%d)",
        pass ? "PASS" : "FAIL",
        p1,
        p2,
        p3,
        m32_aa,
        m32_no,
        m23_aa,
        m23_no);
    return pass ? 0 : 2;
}

#endif /* BOARD_NRF24_EXTRA_DESELECT */
