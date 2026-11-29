#pragma once
#include <gui/canvas.h>
#include <input/input.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    GuiButtonTypeLeft = 0,
    GuiButtonTypeCenter = 1,
    GuiButtonTypeRight = 2,
} GuiButtonType;

typedef void (*ButtonCallback)(GuiButtonType result, InputType type, void* context);

typedef struct WidgetElement WidgetElement;
