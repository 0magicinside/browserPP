#pragma once
#include <flipper_format/flipper_format.h>
#include <lib/subghz/types.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const char* protocol_name;
    uint64_t data;
    uint32_t data_count_bit;
    uint32_t serial;
    uint32_t cnt;
    uint8_t btn;
} SubGhzBlockGeneric;

SubGhzProtocolStatus subghz_block_generic_serialize(
    SubGhzBlockGeneric* instance,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);

SubGhzProtocolStatus subghz_block_generic_deserialize(
    SubGhzBlockGeneric* instance,
    FlipperFormat* flipper_format);

SubGhzProtocolStatus subghz_block_generic_deserialize_check_count_bit(
    SubGhzBlockGeneric* instance,
    FlipperFormat* flipper_format,
    uint16_t min_count_bit_for_found);

bool subghz_block_generic_global_counter_override_get(uint32_t* cnt_p);
