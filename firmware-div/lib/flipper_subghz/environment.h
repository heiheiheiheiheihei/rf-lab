// Reduced SubGhzEnvironment: the selected static protocols do not use the
// keystore/rainbow tables (rolling-code and keystore protocols are excluded;
// RF-Lab explicitly does not clone/replay rolling codes). Only the registry
// hook used by the wrapper is kept.
#pragma once
#include "registry.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SubGhzEnvironment SubGhzEnvironment;
#ifndef DIVF_REGISTRY_TYPES
#define DIVF_REGISTRY_TYPES
typedef struct SubGhzProtocolRegistry SubGhzProtocolRegistry;
typedef struct SubGhzProtocol SubGhzProtocol;
#endif

SubGhzEnvironment* subghz_environment_alloc(void);
void subghz_environment_free(SubGhzEnvironment* instance);
const SubGhzProtocolRegistry*
    subghz_environment_get_protocol_registry(SubGhzEnvironment* instance);
void subghz_environment_set_protocol_registry(
    SubGhzEnvironment* instance,
    const SubGhzProtocolRegistry* protocol_registry);
const char* subghz_environment_get_protocol_name_registry(SubGhzEnvironment* instance, size_t idx);

#ifdef __cplusplus
}
#endif
