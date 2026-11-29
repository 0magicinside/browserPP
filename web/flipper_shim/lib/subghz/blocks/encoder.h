#pragma once
#include <lib/toolbox/level_duration.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int32_t repeat;
    size_t front;
    size_t size_upload;
    bool is_running;
    LevelDuration* upload;
} SubGhzProtocolBlockEncoder;
