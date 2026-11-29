#pragma once
#include <stdint.h>

typedef struct {
    uint8_t parser_step;
    uint32_t te_last;
    uint64_t decode_data;
    uint16_t decode_count_bit;
} SubGhzBlockDecoder;
