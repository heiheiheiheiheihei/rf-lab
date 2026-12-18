#pragma once
#include <assert.h>

#ifndef furi_check
#define furi_check(exp) assert(exp)
#endif
#ifndef furi_assert
#define furi_assert(exp) assert(exp)
#endif
#ifndef furi_crash
#define furi_crash(...) divf_compat_crash()
#endif
void divf_compat_crash(void);
