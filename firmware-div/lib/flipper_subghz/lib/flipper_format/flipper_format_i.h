#pragma once
#include <lib/flipper_format/flipper_format.h>
#include <lib/toolbox/stream/stream.h>

#ifdef __cplusplus
extern "C" {
#endif

Stream* flipper_format_get_raw_stream(FlipperFormat* flipper_format);

#ifdef __cplusplus
}
#endif
