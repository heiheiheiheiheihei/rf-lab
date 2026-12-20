/**
 * @file esp32div_sd_upload.c
 * Serial SD-card file receiver for ESP32-DIV V2 (no native USB OTG).
 *
 * UART0 (CP2102, /dev/ttyUSB0) is the only host link on DIV V2. This task
 * listens for the ASCII trigger "SDUP" at the console baud rate, switches
 * UART0 to 921600 baud, and receives framed file-write commands into /ext.
 * Each DATA frame carries one raw-DEFLATE-compressed block (8 KiB raw max)
 * decoded with the ESP32-S3 ROM tinfl (miniz) routines, so only ~15 MB moves
 * over the wire for the ~30 MB sdcard.zip payload.
 *
 * This is a developer/bring-up utility, not a Flipper user-facing feature.
 * Physical UART access already implies reflashing access on this board.
 */

#include "esp32div_sd_upload.h"

#include <furi.h>
#include <furi_hal.h>
#include <storage/storage.h>

#include <driver/uart.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_rom_crc.h>
#include <miniz.h>

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define TAG "SdUpload"

#define UPLOAD_UART       UART_NUM_0
#define UPLOAD_LOG_BAUD   115200
#define UPLOAD_FAST_BAUD  460800
#define UPLOAD_IDLE_RX_RING    1024
#define UPLOAD_SESSION_RX_RING 8192
#define UPLOAD_READ_CHUNK 1024
#define UPLOAD_STACK_SIZE 6144

#define FRAME_MAGIC0 0xA5
#define FRAME_MAGIC1 0x5A
#define FRAME_MAGIC2 0x42
#define FRAME_MAGIC3 0x59
#define FRAME_MAX_PAYLOAD 4200
#define BLOCK_RAW_MAX     4096

#define IDLE_TIMEOUT_MS   30000
#define BYTE_TIMEOUT_MS   100

enum {
    CmdBegin = 1,
    CmdData = 2,
    CmdEnd = 3,
    CmdQuery = 4,
    CmdSessionEnd = 5,
    AckType = 0x81,
};

enum {
    StOk = 0,
    StIo = 1,
    StParam = 2,
    StDecompress = 3,
    StState = 4,
    StNoMem = 5,
    StNotReady = 6,
    StSizeMismatch = 7,
    StFrame = 8,
};

typedef struct {
    Storage* storage;
    uint8_t* rx_buf;
    uint8_t* frame_payload;
    uint8_t* out_buf;
    tinfl_decompressor* decomp;
    size_t rx_pos;
    size_t rx_len;
    FuriLogLevel prev_furi_log_level;
    bool logs_muted;
    char last_dir[256];
    bool have_last_dir;
} Uploader;

typedef struct {
    File* file;
    uint32_t crc;
    uint32_t total;
    uint32_t expected_size;
} Transfer;

static uint16_t crc16_update(uint16_t crc, const uint8_t* data, size_t len) {
    for(size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for(uint8_t b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static uint16_t crc16_buf(uint16_t crc, const uint8_t* data, size_t len) {
    return crc16_update(crc, data, len);
}

static void mute_logs(Uploader* u) {
    if(u->logs_muted) return;
    u->prev_furi_log_level = furi_log_get_level();
    furi_log_set_level(FuriLogLevelNone);
    esp_log_level_set("*", ESP_LOG_NONE);
    u->logs_muted = true;
}

static void unmute_logs(Uploader* u) {
    if(!u->logs_muted) return;
    furi_log_set_level(u->prev_furi_log_level);
    esp_log_level_set("*", ESP_LOG_INFO);
    u->logs_muted = false;
}

static bool reader_fill(Uploader* u, uint32_t timeout_ms) {
    /* Wait for the first byte, then drain whatever is immediately available
     * with a zero-timeout read. (uart_read_bytes with a non-zero timeout and
     * length > 1 blocks until ALL requested bytes arrive or the timeout
     * expires, which would stall on partial frames.) */
    int n = uart_read_bytes(UPLOAD_UART, u->rx_buf, 1, pdMS_TO_TICKS(timeout_ms));
    if(n != 1) {
        u->rx_pos = 0;
        u->rx_len = 0;
        return false;
    }
    u->rx_pos = 0;
    u->rx_len = 1;
    int m = uart_read_bytes(UPLOAD_UART, u->rx_buf + 1, UPLOAD_READ_CHUNK - 1, 0);
    if(m > 0) u->rx_len += (size_t)m;
    return true;
}

static int reader_getc(Uploader* u, uint32_t timeout_ms) {
    if(u->rx_pos >= u->rx_len) {
        if(!reader_fill(u, timeout_ms)) return -1;
    }
    return u->rx_buf[u->rx_pos++];
}

static bool reader_read(Uploader* u, uint8_t* dst, size_t len, uint32_t timeout_ms) {
    size_t done = 0;
    while(done < len) {
        if(u->rx_pos >= u->rx_len) {
            if(!reader_fill(u, timeout_ms)) return false;
        }
        size_t avail = u->rx_len - u->rx_pos;
        size_t take = avail < (len - done) ? avail : (len - done);
        memcpy(dst + done, u->rx_buf + u->rx_pos, take);
        u->rx_pos += take;
        done += take;
    }
    return true;
}

/* Returns 0 on a valid frame, -1 on idle timeout, other negative on protocol
 * / CRC / read failure. */
static int read_frame(Uploader* u, uint8_t* type, uint16_t* len) {
    static const uint8_t magic[4] = {FRAME_MAGIC0, FRAME_MAGIC1, FRAME_MAGIC2, FRAME_MAGIC3};
    size_t mi = 0;
    uint32_t last_data_tick = furi_get_tick();

    for(;;) {
        int c = reader_getc(u, BYTE_TIMEOUT_MS);
        if(c < 0) {
            if((uint32_t)(furi_get_tick() - last_data_tick) >= furi_ms_to_ticks(IDLE_TIMEOUT_MS)) {
                return -1;
            }
            continue;
        }
        last_data_tick = furi_get_tick();
        if((uint8_t)c == magic[mi]) {
            mi++;
            if(mi == sizeof(magic)) break;
        } else {
            mi = ((uint8_t)c == magic[0]) ? 1 : 0;
        }
    }

    uint8_t hdr[3];
    if(!reader_read(u, hdr, sizeof(hdr), 1000)) return -2;
    *type = hdr[0];
    *len = (uint16_t)hdr[1] | ((uint16_t)hdr[2] << 8);
    if(*len > FRAME_MAX_PAYLOAD) return -3;
    if(*len > 0 && !reader_read(u, u->frame_payload, *len, 2000)) return -2;
    uint8_t crcb[2];
    if(!reader_read(u, crcb, 2, 1000)) return -2;

    uint16_t crc = crc16_buf(0xFFFF, hdr, sizeof(hdr));
    crc = crc16_buf(crc, u->frame_payload, *len);
    uint16_t got = (uint16_t)crcb[0] | ((uint16_t)crcb[1] << 8);
    if(crc != got) return -4;
    return 0;
}

static void send_ack(Uploader* u, uint8_t status, const uint8_t* extra, uint8_t extra_len) {
    uint8_t payload[16];
    uint8_t len = 1 + extra_len;
    if(len > sizeof(payload)) extra_len = sizeof(payload) - 1;
    payload[0] = status;
    if(extra_len > 0) memcpy(payload + 1, extra, extra_len);

    uint8_t out[4 + 3 + sizeof(payload) + 2];
    size_t o = 0;
    out[o++] = FRAME_MAGIC0;
    out[o++] = FRAME_MAGIC1;
    out[o++] = FRAME_MAGIC2;
    out[o++] = FRAME_MAGIC3;
    uint8_t hdr[3] = {AckType, (uint8_t)len, 0};
    memcpy(out + o, hdr, 3);
    o += 3;
    memcpy(out + o, payload, len);
    o += len;
    uint16_t crc = crc16_buf(0xFFFF, out + 4, 3u + len);
    out[o++] = (uint8_t)(crc & 0xFF);
    out[o++] = (uint8_t)(crc >> 8);
    uart_write_bytes(UPLOAD_UART, out, o);
}

static void send_ack_done(void) {
    uart_wait_tx_done(UPLOAD_UART, pdMS_TO_TICKS(1000));
}

static bool valid_ext_path(const char* path) {
    size_t n = strlen(path);
    if(n < 6 || n > 250) return false;
    if(strncmp(path, "/ext/", 5) != 0) return false;
    if(strstr(path, "..") != NULL) return false;
    if(strchr(path, '\\') != NULL) return false;
    return true;
}

static FS_Error ensure_parent_dirs(Storage* storage, const char* path) {
    char tmp[256];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    char* p = tmp + 5; /* after "/ext/" */
    while((p = strchr(p, '/')) != NULL) {
        *p = '\0';
        FS_Error err = storage_common_mkdir(storage, tmp);
        *p = '/';
        if(err != FSE_OK && err != FSE_EXIST) return err;
        p++;
    }
    return FSE_OK;
}

static void file_abort(Transfer* tr) {
    if(tr->file) {
        storage_file_close(tr->file);
        storage_file_free(tr->file);
        tr->file = NULL;
    }
}

static void handle_begin(Uploader* u, Transfer* tr, const uint8_t* p, uint16_t len) {
    if(tr->file) file_abort(tr);
    if(len < 6) {
        uint8_t e = 0;
        send_ack(u, StParam, &e, 1);
        return;
    }
    uint16_t plen = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
    uint32_t fsize = (uint32_t)p[2] | ((uint32_t)p[3] << 8) | ((uint32_t)p[4] << 16) |
                     ((uint32_t)p[5] << 24);
    if(plen == 0 || (uint32_t)plen + 6u > len || plen >= 255) {
        uint8_t e = 0;
        send_ack(u, StParam, &e, 1);
        return;
    }
    char path[256];
    memcpy(path, p + 6, plen);
    path[plen] = '\0';
    if(!valid_ext_path(path)) {
        uint8_t e = 0;
        send_ack(u, StParam, &e, 1);
        return;
    }
    /* Zip entries are sent grouped by directory. Re-running mkdir for every
     * ancestor on every file costs several SD directory reads per file at
     * 1 MHz; only ensure parents when the directory actually changes. */
    char dir[256];
    strncpy(dir, path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    char* last_slash = strrchr(dir, '/');
    if(last_slash) *last_slash = '\0';
    if(!u->have_last_dir || strcmp(u->last_dir, dir) != 0) {
        FS_Error mk = ensure_parent_dirs(u->storage, path);
        if(mk != FSE_OK) {
            uint8_t e = (uint8_t)mk;
            send_ack(u, StIo, &e, 1);
            return;
        }
        strncpy(u->last_dir, dir, sizeof(u->last_dir) - 1);
        u->last_dir[sizeof(u->last_dir) - 1] = '\0';
        u->have_last_dir = true;
    }
    File* f = storage_file_alloc(u->storage);
    if(!f) {
        uint8_t e = 0;
        send_ack(u, StNoMem, &e, 1);
        return;
    }
    if(!storage_file_open(f, path, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        uint8_t e = (uint8_t)storage_file_get_error(f);
        storage_file_close(f);
        storage_file_free(f);
        send_ack(u, StIo, &e, 1);
        return;
    }
    tr->file = f;
    tr->crc = 0;
    tr->total = 0;
    tr->expected_size = fsize;
    uint8_t e = 0;
    send_ack(u, StOk, &e, 1);
}

static void handle_data(Uploader* u, Transfer* tr, const uint8_t* p, uint16_t len) {
    if(!tr->file) {
        uint8_t e = 0;
        send_ack(u, StState, &e, 1);
        return;
    }
    if(len < 2) {
        uint8_t e = 0;
        send_ack(u, StParam, &e, 1);
        return;
    }
    uint16_t raw_len = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
    if(raw_len == 0 || raw_len > BLOCK_RAW_MAX) {
        uint8_t e = 0;
        send_ack(u, StParam, &e, 1);
        return;
    }
    size_t comp_len = (size_t)len - 2u;
    size_t in_bytes = comp_len;
    size_t out_bytes = raw_len;
    tinfl_init(u->decomp);
    tinfl_status st = tinfl_decompress(
        u->decomp,
        p + 2,
        &in_bytes,
        u->out_buf,
        u->out_buf,
        &out_bytes,
        TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if(st != TINFL_STATUS_DONE || out_bytes != raw_len) {
        uint8_t e = (uint8_t)(st == TINFL_STATUS_DONE ? out_bytes : (size_t)(-st));
        send_ack(u, StDecompress, &e, 1);
        return;
    }
    size_t wr = storage_file_write(tr->file, u->out_buf, raw_len);
    if(wr != raw_len) {
        uint8_t e = (uint8_t)storage_file_get_error(tr->file);
        send_ack(u, StIo, &e, 1);
        return;
    }
    tr->crc = esp_rom_crc32_le(tr->crc, u->out_buf, raw_len);
    tr->total += raw_len;
    uint8_t e = 0;
    send_ack(u, StOk, &e, 1);
}

static void handle_end(Uploader* u, Transfer* tr) {
    if(!tr->file) {
        uint8_t e = 0;
        send_ack(u, StState, &e, 1);
        return;
    }
    bool close_ok = storage_file_close(tr->file);
    storage_file_free(tr->file);
    tr->file = NULL;
    uint8_t extra[8];
    extra[0] = tr->crc & 0xFF;
    extra[1] = (tr->crc >> 8) & 0xFF;
    extra[2] = (tr->crc >> 16) & 0xFF;
    extra[3] = (tr->crc >> 24) & 0xFF;
    extra[4] = tr->total & 0xFF;
    extra[5] = (tr->total >> 8) & 0xFF;
    extra[6] = (tr->total >> 16) & 0xFF;
    extra[7] = (tr->total >> 24) & 0xFF;
    if(!close_ok) {
        send_ack(u, StIo, extra, sizeof(extra));
    } else if(tr->total != tr->expected_size) {
        send_ack(u, StSizeMismatch, extra, sizeof(extra));
    } else {
        send_ack(u, StOk, extra, sizeof(extra));
    }
}

static void handle_query(Uploader* u, const uint8_t* p, uint16_t len) {
    uint8_t extra[5] = {0};
    if(len < 2) {
        send_ack(u, StParam, extra, sizeof(extra));
        return;
    }
    uint16_t plen = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
    if(plen == 0 || (uint32_t)plen + 2u > len || plen >= 255) {
        send_ack(u, StParam, extra, sizeof(extra));
        return;
    }
    char path[256];
    memcpy(path, p + 2, plen);
    path[plen] = '\0';
    if(!valid_ext_path(path)) {
        send_ack(u, StParam, extra, sizeof(extra));
        return;
    }
    FileInfo info = {0};
    if(storage_common_stat(u->storage, path, &info) == FSE_OK &&
       !(info.flags & FSF_DIRECTORY)) {
        extra[0] = 1;
        uint32_t sz = (uint32_t)info.size;
        extra[1] = sz & 0xFF;
        extra[2] = (sz >> 8) & 0xFF;
        extra[3] = (sz >> 16) & 0xFF;
        extra[4] = (sz >> 24) & 0xFF;
    }
    send_ack(u, StOk, extra, sizeof(extra));
}

static bool session_begin_handshake(void) {
    static const char trigger[] = "SDUP";
    size_t matched = 0;

    for(;;) {
        uint8_t c = 0;
        int n = uart_read_bytes(UPLOAD_UART, &c, 1, pdMS_TO_TICKS(200));
        if(n <= 0) continue;
        if(c == (uint8_t)trigger[matched]) {
            matched++;
            if(matched == sizeof(trigger) - 1) return true;
        } else {
            matched = (c == (uint8_t)trigger[0]) ? 1 : 0;
        }
    }
}

static void run_upload_session(Uploader* u, Transfer* tr) {
    mute_logs(u);
    furi_delay_ms(30);
    uart_flush_input(UPLOAD_UART);
    uart_set_baudrate(UPLOAD_UART, UPLOAD_FAST_BAUD);
    furi_delay_ms(100);
    static const char ready[] = "\r\nSDUP:READY:460800\r\n";
    uart_write_bytes(UPLOAD_UART, ready, sizeof(ready) - 1);
    uart_wait_tx_done(UPLOAD_UART, pdMS_TO_TICKS(1000));

    u->rx_pos = 0;
    u->rx_len = 0;
    u->have_last_dir = false;
    bool session_end = false;
    while(!session_end) {
        uint8_t type = 0;
        uint16_t len = 0;
        int rc = read_frame(u, &type, &len);
        if(rc != 0) {
            if(rc == -1) {
                file_abort(tr);
                break;
            }
            /* Incomplete or corrupt frame: tell the host to resend it. The
             * stream is resynchronised on the next MAGIC scan. */
            uint8_t e = 0;
            send_ack(u, StFrame, &e, 1);
            send_ack_done();
            continue;
        }
        switch(type) {
        case CmdBegin:
            handle_begin(u, tr, u->frame_payload, len);
            break;
        case CmdData:
            handle_data(u, tr, u->frame_payload, len);
            break;
        case CmdEnd:
            handle_end(u, tr);
            break;
        case CmdQuery:
            handle_query(u, u->frame_payload, len);
            break;
        case CmdSessionEnd: {
            file_abort(tr);
            uint8_t e = 0;
            send_ack(u, StOk, &e, 1);
            send_ack_done();
            session_end = true;
            break;
        }
        default: {
            uint8_t e = 0;
            send_ack(u, StParam, &e, 1);
            break;
        }
        }
        send_ack_done();
    }

    file_abort(tr);
    furi_delay_ms(80);
    uart_set_baudrate(UPLOAD_UART, UPLOAD_LOG_BAUD);
    furi_delay_ms(30);
    uart_flush_input(UPLOAD_UART);
    unmute_logs(u);
}

static bool session_alloc(Uploader* u) {
    u->rx_buf = malloc(UPLOAD_READ_CHUNK);
    u->frame_payload = malloc(FRAME_MAX_PAYLOAD);
    u->out_buf = malloc(BLOCK_RAW_MAX);
    u->decomp = malloc(sizeof(tinfl_decompressor));
    if(u->rx_buf && u->frame_payload && u->out_buf && u->decomp) return true;
    free(u->rx_buf);
    free(u->frame_payload);
    free(u->out_buf);
    free(u->decomp);
    u->rx_buf = NULL;
    u->frame_payload = NULL;
    u->out_buf = NULL;
    u->decomp = NULL;
    return false;
}

static void session_free(Uploader* u) {
    free(u->rx_buf);
    free(u->frame_payload);
    free(u->out_buf);
    free(u->decomp);
    u->rx_buf = NULL;
    u->frame_payload = NULL;
    u->out_buf = NULL;
    u->decomp = NULL;
}

static bool uploader_uart_install(size_t rx_ring) {
    if(uart_is_driver_installed(UPLOAD_UART)) {
        esp_err_t derr = uart_driver_delete(UPLOAD_UART);
        if(derr != ESP_OK) {
            ESP_LOGE(TAG, "UART0 driver delete failed: %s", esp_err_to_name(derr));
            return false;
        }
    }
    esp_err_t err = uart_driver_install(UPLOAD_UART, rx_ring, 0, 0, NULL, 0);
    if(err != ESP_OK) {
        ESP_LOGE(TAG, "UART0 driver install failed (ring=%u): %s",
            (unsigned)rx_ring, esp_err_to_name(err));
        return false;
    }
    uart_set_baudrate(UPLOAD_UART, UPLOAD_LOG_BAUD);
    return true;
}

static int32_t uploader_task(void* context) {
    UNUSED(context);
    Uploader* u = NULL;
    while(!u) {
        u = calloc(1, sizeof(Uploader));
        if(!u) furi_delay_ms(1000);
    }

    /* Keep only a small idle RX ring so the bring-up utility does not hold
     * ~7 KiB of internal heap while unused (matters for BLE HID on no-PSRAM).
     * The full 8 KiB ring is installed only for the duration of an upload. */
    while(!uploader_uart_install(UPLOAD_IDLE_RX_RING)) {
        furi_delay_ms(2000);
    }

    while(!furi_record_exists(RECORD_STORAGE)) {
        furi_delay_ms(100);
    }
    u->storage = furi_record_open(RECORD_STORAGE);
    while(storage_sd_status(u->storage) != FSE_OK) {
        furi_delay_ms(200);
    }
    ESP_LOGI(
        TAG,
        "listening on UART0 (trigger 'SDUP' @%d) free=%u largest=%u",
        UPLOAD_LOG_BAUD,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    for(;;) {
        if(!session_begin_handshake()) continue;
        if(!uploader_uart_install(UPLOAD_SESSION_RX_RING)) {
            furi_delay_ms(500);
            continue;
        }
        if(!session_alloc(u)) {
            ESP_LOGE(
                TAG,
                "session buffer allocation failed: free=%u largest=%u",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            uploader_uart_install(UPLOAD_IDLE_RX_RING);
            furi_delay_ms(500);
            continue;
        }
        Transfer tr = {0};
        run_upload_session(u, &tr);
        session_free(u);
        uploader_uart_install(UPLOAD_IDLE_RX_RING);
        ESP_LOGI(
            TAG,
            "session finished: free=%u largest=%u",
            (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
            (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }

    return 0;
}

void esp32div_sd_upload_start(void) {
    FuriThread* thread = furi_thread_alloc_service(
        "SdUpload", UPLOAD_STACK_SIZE, uploader_task, NULL);
    furi_thread_set_appid(thread, "storage");
    furi_thread_start(thread);
}
