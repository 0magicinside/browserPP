#pragma once
#include <math.h>
#include <stdbool.h>

static inline bool float_is_equal(float a, float b) {
    return fabsf(a - b) <= 1e-6f * fmaxf(1.0f, fmaxf(fabsf(a), fabsf(b)));
}
