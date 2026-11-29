#pragma once
#include <stdbool.h>
#include <stdint.h>

#define LevelDurationReset 0x7FFFFFFFU
#define LevelDurationWait 0x7FFFFFFEU

typedef struct {
    uint32_t duration : 31;
    uint32_t level : 1;
} LevelDuration;

static inline LevelDuration level_duration_make(bool level, uint32_t duration) {
    LevelDuration ld;
    ld.duration = duration & 0x7FFFFFFFU;
    ld.level = level ? 1U : 0U;
    return ld;
}

static inline LevelDuration level_duration_reset(void) {
    LevelDuration ld;
    ld.duration = LevelDurationReset;
    ld.level = 1U;
    return ld;
}

static inline LevelDuration level_duration_wait(void) {
    LevelDuration ld;
    ld.duration = LevelDurationWait;
    ld.level = 1U;
    return ld;
}

static inline bool level_duration_is_reset(LevelDuration level_duration) {
    return level_duration.duration == LevelDurationReset;
}

static inline bool level_duration_is_wait(LevelDuration level_duration) {
    return level_duration.duration == LevelDurationWait;
}

static inline bool level_duration_get_level(LevelDuration level_duration) {
    return level_duration.level != 0;
}

static inline uint32_t level_duration_get_duration(LevelDuration level_duration) {
    return level_duration.duration;
}
