#include "zh_i18n.h"

static uint64_t zh_fnv1a64(const char* str) {
    uint64_t hash = 14695981039346656037ULL;
    for(const unsigned char* p = (const unsigned char*)str; *p; p++) {
        hash ^= *p;
        hash *= 1099511628211ULL;
    }
    return hash;
}

bool zh_string_has_non_ascii(const char* str) {
    if(!str) return false;
    for(const unsigned char* p = (const unsigned char*)str; *p; p++) {
        if(*p & 0x80) return true;
    }
    return false;
}

const char* zh_translate(const char* str) {
    if(!str || !*str) return str;
    const uint64_t hash = zh_fnv1a64(str);
    uint32_t low = 0;
    uint32_t high = zh_lookup_count;
    while(low < high) {
        const uint32_t mid = low + ((high - low) >> 1);
        const uint64_t mid_hash = zh_lookup_entries[mid].hash;
        if(mid_hash == hash) {
            return &zh_lookup_pool[zh_lookup_entries[mid].offset];
        }
        if(mid_hash < hash) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return str;
}
