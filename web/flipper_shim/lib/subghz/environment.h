#pragma once
#include <lib/subghz/protocols/base.h>
#include <lib/subghz/subghz_keystore.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct SubGhzEnvironment SubGhzEnvironment;

SubGhzEnvironment* subghz_environment_alloc(void);
void subghz_environment_free(SubGhzEnvironment* instance);

bool subghz_environment_load_keystore(SubGhzEnvironment* instance, const char* filename);
SubGhzKeystore* subghz_environment_get_keystore(SubGhzEnvironment* instance);

void subghz_environment_set_protocol_registry(
    SubGhzEnvironment* instance,
    const SubGhzProtocolRegistry* protocol_registry);
const SubGhzProtocolRegistry* subghz_environment_get_protocol_registry(
    const SubGhzEnvironment* instance);
const SubGhzProtocol* subghz_environment_get_protocol_by_name(
    const SubGhzEnvironment* instance,
    const char* name);

const char* subghz_environment_get_alps_preset_by_name(
    SubGhzEnvironment* instance,
    const char* preset_name);
