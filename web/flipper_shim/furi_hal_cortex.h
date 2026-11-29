#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t start;
    uint32_t value;
} FuriHalCortexTimer;

FuriHalCortexTimer furi_hal_cortex_timer_get(uint32_t timeout_us);
bool furi_hal_cortex_timer_is_expired(FuriHalCortexTimer timer);
void furi_hal_cortex_delay_us(uint32_t microseconds);
