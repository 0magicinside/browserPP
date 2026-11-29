#pragma once
#include <flipper_format/flipper_format.h>
#include <lib/subghz/environment.h>
#include <lib/toolbox/level_duration.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct SubGhzTransmitter SubGhzTransmitter;

SubGhzTransmitter* subghz_transmitter_alloc_init(
    SubGhzEnvironment* environment,
    const char* protocol_name);
void subghz_transmitter_free(SubGhzTransmitter* instance);
SubGhzProtocolStatus subghz_transmitter_deserialize(
    SubGhzTransmitter* instance,
    FlipperFormat* flipper_format);
void subghz_transmitter_stop(SubGhzTransmitter* instance);
LevelDuration subghz_transmitter_yield(void* context);
SubGhzProtocolEncoderBase* subghz_transmitter_get_protocol_instance(SubGhzTransmitter* instance);
