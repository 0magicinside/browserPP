#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CANVAS_WIDTH 128
#define CANVAS_HEIGHT 64

typedef enum {
    ColorWhite = 0x00,
    ColorBlack = 0x01,
    ColorXOR = 0x02,
} Color;

typedef enum {
    AlignLeft = 0,
    AlignRight,
    AlignTop,
    AlignBottom,
    AlignCenter,
} Align;

typedef enum {
    FontPrimary = 0,
    FontSecondary,
    FontKeyboard,
    FontBigNumbers,
} Font;

typedef struct {
    const uint8_t width;
    const uint8_t height;
    const uint8_t frame_count;
    const uint8_t frame_rate;
    const uint8_t* const* frames;
} Icon;

typedef struct IconAnimation IconAnimation;

typedef struct Canvas Canvas;

Canvas* pp_canvas_create(void);
void pp_canvas_destroy(Canvas* canvas);
const uint8_t* pp_canvas_get_buffer(const Canvas* canvas);

void canvas_clear(Canvas* canvas);
size_t canvas_width(const Canvas* canvas);
size_t canvas_height(const Canvas* canvas);
void canvas_set_color(Canvas* canvas, Color color);
void canvas_invert_color(Canvas* canvas);
void canvas_set_font(Canvas* canvas, Font font);
uint8_t canvas_current_font_height(const Canvas* canvas);
uint16_t canvas_string_width(Canvas* canvas, const char* str);

void canvas_draw_dot(Canvas* canvas, int32_t x, int32_t y);
void canvas_draw_box(Canvas* canvas, int32_t x, int32_t y, size_t width, size_t height);
void canvas_draw_frame(Canvas* canvas, int32_t x, int32_t y, size_t width, size_t height);
void canvas_draw_rbox(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height,
    size_t radius);
void canvas_draw_rframe(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height,
    size_t radius);
void canvas_draw_line(Canvas* canvas, int32_t x1, int32_t y1, int32_t x2, int32_t y2);
void canvas_draw_circle(Canvas* canvas, int32_t x, int32_t y, size_t radius);
void canvas_draw_disc(Canvas* canvas, int32_t x, int32_t y, size_t radius);
void canvas_draw_str(Canvas* canvas, int32_t x, int32_t y, const char* str);
void canvas_draw_str_aligned(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    Align horizontal,
    Align vertical,
    const char* str);
void canvas_draw_icon(Canvas* canvas, int32_t x, int32_t y, const Icon* icon);
void canvas_draw_xbm(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height,
    const uint8_t* bitmap);
