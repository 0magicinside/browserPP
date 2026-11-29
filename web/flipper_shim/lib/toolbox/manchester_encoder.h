#pragma once
#include <lib/toolbox/level_duration.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ManchesterEncoderResultShortLow = 0,
    ManchesterEncoderResultShortHigh,
    ManchesterEncoderResultLongLow,
    ManchesterEncoderResultLongHigh,
} ManchesterEncoderResult;

typedef struct {
    uint8_t prev_bit;
    uint8_t step;
} ManchesterEncoderState;

void manchester_encoder_reset(ManchesterEncoderState* state);
bool manchester_encoder_advance(
    ManchesterEncoderState* state,
    const bool curr_bit,
    ManchesterEncoderResult* result);
LevelDuration manchester_encoder_finish(ManchesterEncoderState* state);
