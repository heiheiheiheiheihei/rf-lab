/**
 * @file zh_i18n.h
 *
 * Display-layer Simplified Chinese localization for the ESP32-DIV Flipper port.
 *
 * English UI strings stay untouched in the upstream sources. The canvas text
 * entry points call zh_translate() before measuring/drawing; strings listed in
 * localization/zh_CN/zh-CN.tsv are replaced by their Chinese text and drawn with
 * the compiled primary_zh u8g2 font. Unknown strings fall back to the original
 * English and the original font.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** sizeof lookup entry, generated in zh_strings.c */
typedef struct {
    uint64_t hash; /**< FNV-1a 64-bit hash of the UTF-8 English key */
    uint32_t offset; /**< byte offset into zh_lookup_pool */
} ZhLookupEntry;

/** Return the translation for str, or str itself when there is none. */
const char* zh_translate(const char* str);

/** True when str contains at least one non-ASCII byte. */
bool zh_string_has_non_ascii(const char* str);

extern const ZhLookupEntry zh_lookup_entries[];
extern const uint32_t zh_lookup_count;
extern const char zh_lookup_pool[];

/** Generated u8g2 font with ASCII + the CJK glyphs used by the translations. */
extern const uint8_t primary_zh[];

#ifdef __cplusplus
}
#endif
