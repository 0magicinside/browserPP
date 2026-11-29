#pragma once
#include <stdint.h>

typedef struct {
    uint32_t te_short;
    uint32_t te_long;
    uint32_t te_delta;
    uint8_t min_count_bit_for_found;
} SubGhzBlockConst;
