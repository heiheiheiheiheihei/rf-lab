// Only stream_clean() is used by the vendored generic block; the in-memory
// FlipperFormat owns a FuriString and exposes it through this wrapper.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FuriString FuriString;

typedef struct Stream {
  FuriString* data;
} Stream;

void stream_clean(Stream* stream);

#ifdef __cplusplus
}
#endif
