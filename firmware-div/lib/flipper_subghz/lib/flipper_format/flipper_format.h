// Minimal in-memory FlipperFileFormat used by the vendored Sub-GHz protocols
// for .sub serialization/deserialization. Only the functions the protocol code
// calls are provided; file I/O is an optional extra (not used on device).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "furi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlipperFormat FlipperFormat;
typedef struct Storage Storage;

FlipperFormat* flipper_format_string_alloc(void);
FlipperFormat* flipper_format_file_alloc(Storage* storage);
void flipper_format_free(FlipperFormat* flipper_format);

bool flipper_format_file_open_existing(FlipperFormat* flipper_format, const char* path);
bool flipper_format_file_open_append(FlipperFormat* flipper_format, const char* path);
bool flipper_format_file_open_always(FlipperFormat* flipper_format, const char* path);
bool flipper_format_file_close(FlipperFormat* flipper_format);

bool flipper_format_write_header_cstr(
    FlipperFormat* flipper_format,
    const char* type,
    const uint32_t version);
bool flipper_format_write_comment_cstr(FlipperFormat* flipper_format, const char* comment);
bool flipper_format_write_string_cstr(
    FlipperFormat* flipper_format,
    const char* key,
    const char* value);
bool flipper_format_write_uint32(
    FlipperFormat* flipper_format,
    const char* key,
    const uint32_t* data,
    size_t data_size);
bool flipper_format_write_int32(
    FlipperFormat* flipper_format,
    const char* key,
    const int32_t* data,
    size_t data_size);
bool flipper_format_write_hex(
    FlipperFormat* flipper_format,
    const char* key,
    const uint8_t* data,
    size_t data_size);
bool flipper_format_update_hex(
    FlipperFormat* flipper_format,
    const char* key,
    const uint8_t* data,
    size_t data_size);

bool flipper_format_read_header(
    FlipperFormat* flipper_format,
    FuriString* type,
    uint32_t* version);
bool flipper_format_read_string(
    FlipperFormat* flipper_format,
    const char* key,
    FuriString* data);
bool flipper_format_read_uint32(
    FlipperFormat* flipper_format,
    const char* key,
    uint32_t* data,
    size_t data_size);
bool flipper_format_read_int32(
    FlipperFormat* flipper_format,
    const char* key,
    int32_t* data,
    size_t data_size);
bool flipper_format_read_hex(
    FlipperFormat* flipper_format,
    const char* key,
    uint8_t* data,
    size_t data_size);
bool flipper_format_rewind(FlipperFormat* flipper_format);
bool flipper_format_update_uint32(
    FlipperFormat* flipper_format,
    const char* key,
    const uint32_t* data,
    size_t data_size);

// DIV extensions (not part of the upstream FlipperFormat API).
FlipperFormat* divf_flipper_format_alloc_from_text(const char* text);
const char* divf_flipper_format_get_text(FlipperFormat* flipper_format);

#ifdef __cplusplus
}
#endif
