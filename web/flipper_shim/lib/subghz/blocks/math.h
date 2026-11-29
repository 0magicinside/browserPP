#pragma once
#include <lib/subghz/blocks/decoder.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DURATION_DIFF(x, y) (((x) < (y)) ? ((y) - (x)) : ((x) - (y)))

void subghz_protocol_blocks_add_bit(SubGhzBlockDecoder* decoder, uint8_t bit);
uint64_t subghz_protocol_blocks_reverse_key(uint64_t key, uint8_t count_bit);
uint8_t subghz_protocol_blocks_get_hash_data(SubGhzBlockDecoder* decoder, size_t len);
uint8_t subghz_protocol_blocks_crc8(
    const uint8_t* message,
    size_t nBytes,
    uint8_t polynomial,
    uint8_t init);
uint16_t subghz_protocol_blocks_crc16(
    const uint8_t* message,
    size_t nBytes,
    uint16_t polynomial,
    uint16_t init);
uint8_t subghz_protocol_blocks_parity8(uint8_t byte);
