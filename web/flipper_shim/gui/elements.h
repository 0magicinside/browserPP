#pragma once
#include <core/string.h>
#include <gui/canvas.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void elements_frame(Canvas* canvas, int32_t x, int32_t y, size_t width, size_t height);
void elements_slightly_rounded_box(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height);
void elements_slightly_rounded_frame(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height);
void elements_bold_rounded_frame(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height);

void elements_button_left(Canvas* canvas, const char* str);
void elements_button_right(Canvas* canvas, const char* str);
void elements_button_center(Canvas* canvas, const char* str);

void elements_scrollbar(Canvas* canvas, uint16_t pos, uint16_t count);
void elements_scrollbar_pos(
    Canvas* canvas,
    uint8_t x,
    uint8_t y,
    uint8_t height,
    uint16_t pos,
    uint16_t count);

void elements_string_fit_width(Canvas* canvas, FuriString* string, uint8_t width);
void elements_multiline_text(Canvas* canvas, int32_t x, int32_t y, const char* text);
void elements_multiline_text_aligned(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    Align horizontal,
    Align vertical,
    const char* text);
void elements_scrollable_text_line(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    const char* string,
    size_t scroll_counter,
    bool ellipsis);

void elements_scrollable_text_line_str(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    const FuriString* string,
    size_t scroll_counter,
    bool ellipsis);

#define elements_scrollable_text_line(canvas, x, y, width, str, scroll, ell) \
    _Generic((str),                                                          \
        const FuriString*: elements_scrollable_text_line_str,                \
        FuriString*: elements_scrollable_text_line_str,                      \
        default: elements_scrollable_text_line)(canvas, x, y, width, str, scroll, ell)
