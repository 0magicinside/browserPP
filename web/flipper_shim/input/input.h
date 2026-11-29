#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    InputKeyUp = 0,
    InputKeyDown,
    InputKeyRight,
    InputKeyLeft,
    InputKeyOk,
    InputKeyBack,
    InputKeyMAX,
} InputKey;

typedef enum {
    InputTypePress = 0,
    InputTypeRelease,
    InputTypeShort,
    InputTypeLong,
    InputTypeRepeat,
    InputTypeMAX,
} InputType;

typedef struct {
    uint32_t sequence;
    uint64_t sequence_int;
    InputKey key;
    InputType type;
} InputEvent;
