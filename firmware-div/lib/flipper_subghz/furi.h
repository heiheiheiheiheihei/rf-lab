// Minimal Furi compatibility layer for the vendored Flipper Sub-GHz protocol
// library (GPL-3.0, see LICENSE-GPL-3.0.txt). Only what the protocol decoders /
// encoders actually use is implemented: FuriString, assertions/logging, a few
// stubs. It is host-compilable (no Arduino headers).
#pragma once
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef EXT_PATH
#define EXT_PATH(path) path
#endif
#ifndef UNUSED
#define UNUSED(x) ((void)(x))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FuriString FuriString;

FuriString* furi_string_alloc(void);
FuriString* furi_string_alloc_set(const char* value);
void furi_string_free(FuriString* string);
void furi_string_set(FuriString* string, const char* value);
void furi_string_set_n(FuriString* string, const FuriString* source, size_t offset, size_t length);
void furi_string_cat(FuriString* string, const char* value);
void furi_string_cat_printf(FuriString* string, const char* format, ...);
void furi_string_printf(FuriString* string, const char* format, ...);
const char* furi_string_get_cstr(const FuriString* string);
size_t furi_string_size(const FuriString* string);
void furi_string_clear(FuriString* string);

void furi_delay_ms(uint32_t milliseconds);
void divf_compat_crash(void);

#ifndef furi_assert
#define furi_assert(exp) assert(exp)
#endif
#ifndef furi_check
#define furi_check(exp) assert(exp)
#endif
#ifndef furi_crash
#define furi_crash(...) divf_compat_crash()
#endif

#ifndef FURI_LOG_E
#define FURI_LOG_E(tag, ...) ((void)0)
#endif
#ifndef FURI_LOG_W
#define FURI_LOG_W(tag, ...) ((void)0)
#endif
#ifndef FURI_LOG_I
#define FURI_LOG_I(tag, ...) ((void)0)
#endif
#ifndef FURI_LOG_D
#define FURI_LOG_D(tag, ...) ((void)0)
#endif
#ifndef FURI_LOG_RAW_D
#define FURI_LOG_RAW_D(...) ((void)0)
#endif

#ifdef __cplusplus
}
#endif
