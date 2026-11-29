#include <gui/canvas.h>
#include <stdlib.h>
#include <string.h>

extern uint8_t pp_font_get_height(Font font);
extern uint8_t pp_font_glyph_advance(Font font, char ch);
extern void pp_font_draw_glyph(
    Font font,
    char ch,
    int32_t x,
    int32_t baseline_y,
    void (*plot)(void* ctx, int32_t px, int32_t py),
    void* ctx);

struct Canvas {
    uint8_t pixels[CANVAS_WIDTH * CANVAS_HEIGHT];
    Color color;
    Font font;
    int32_t clip_x0;
    int32_t clip_x1;
};

static inline void canvas_plot_pixel(Canvas* c, int32_t x, int32_t y) {
    if(!c || x < c->clip_x0 || x >= c->clip_x1 || x < 0 || x >= CANVAS_WIDTH || y < 0 ||
       y >= CANVAS_HEIGHT) {
        return;
    }
    size_t idx = (size_t)y * CANVAS_WIDTH + (size_t)x;
    if(c->color == ColorBlack)
        c->pixels[idx] = 1;
    else if(c->color == ColorWhite)
        c->pixels[idx] = 0;
    else
        c->pixels[idx] ^= 1;
}

static void plot_cb(void* ctx, int32_t px, int32_t py) {
    canvas_plot_pixel((Canvas*)ctx, px, py);
}

void pp_canvas_set_clip_x(Canvas* canvas, int32_t x0, int32_t x1) {
    if(!canvas) return;
    canvas->clip_x0 = x0 < 0 ? 0 : x0;
    canvas->clip_x1 = x1 > CANVAS_WIDTH ? CANVAS_WIDTH : x1;
}

void pp_canvas_reset_clip(Canvas* canvas) {
    if(!canvas) return;
    canvas->clip_x0 = 0;
    canvas->clip_x1 = CANVAS_WIDTH;
}

Canvas* pp_canvas_create(void) {
    Canvas* c = (Canvas*)calloc(1, sizeof(Canvas));
    if(c) {
        c->color = ColorBlack;
        c->font = FontSecondary;
        c->clip_x0 = 0;
        c->clip_x1 = CANVAS_WIDTH;
    }
    return c;
}

void pp_canvas_destroy(Canvas* canvas) {
    free(canvas);
}

const uint8_t* pp_canvas_get_buffer(const Canvas* canvas) {
    return canvas ? canvas->pixels : NULL;
}

void canvas_clear(Canvas* canvas) {
    if(!canvas) return;
    memset(canvas->pixels, 0, sizeof(canvas->pixels));
    canvas->color = ColorBlack;
    canvas->font = FontSecondary;
    canvas->clip_x0 = 0;
    canvas->clip_x1 = CANVAS_WIDTH;
}

size_t canvas_width(const Canvas* canvas) {
    (void)canvas;
    return CANVAS_WIDTH;
}

size_t canvas_height(const Canvas* canvas) {
    (void)canvas;
    return CANVAS_HEIGHT;
}

void canvas_set_color(Canvas* canvas, Color color) {
    if(canvas) canvas->color = color;
}

void canvas_invert_color(Canvas* canvas) {
    if(!canvas) return;
    if(canvas->color == ColorBlack)
        canvas->color = ColorWhite;
    else if(canvas->color == ColorWhite)
        canvas->color = ColorBlack;
}

void canvas_set_font(Canvas* canvas, Font font) {
    if(canvas) canvas->font = font;
}

uint8_t canvas_current_font_height(const Canvas* canvas) {
    return pp_font_get_height(canvas ? canvas->font : FontSecondary);
}

uint16_t canvas_string_width(Canvas* canvas, const char* str) {
    if(!canvas || !str || !*str) return 0;
    int32_t w = 0;
    for(const char* p = str; *p; p++) {
        w += pp_font_glyph_advance(canvas->font, *p);
    }
    if(w > 0) w -= 1; /* Trim trailing 1px inter-char spacing */
    return w > 0 ? (uint16_t)w : 0;
}

void canvas_draw_dot(Canvas* canvas, int32_t x, int32_t y) {
    canvas_plot_pixel(canvas, x, y);
}

void canvas_draw_box(Canvas* canvas, int32_t x, int32_t y, size_t width, size_t height) {
    if(!canvas || width == 0 || height == 0) return;
    for(size_t dy = 0; dy < height; dy++) {
        for(size_t dx = 0; dx < width; dx++) {
            canvas_plot_pixel(canvas, x + (int32_t)dx, y + (int32_t)dy);
        }
    }
}

void canvas_draw_frame(Canvas* canvas, int32_t x, int32_t y, size_t width, size_t height) {
    if(!canvas || width == 0 || height == 0) return;
    int32_t x2 = x + (int32_t)width - 1;
    int32_t y2 = y + (int32_t)height - 1;
    for(int32_t i = x; i <= x2; i++) {
        canvas_plot_pixel(canvas, i, y);
        if(height > 1) canvas_plot_pixel(canvas, i, y2);
    }
    for(int32_t j = y + 1; j < y2; j++) {
        canvas_plot_pixel(canvas, x, j);
        if(width > 1) canvas_plot_pixel(canvas, x2, j);
    }
}

static bool point_in_rounded_corner(int32_t dx, int32_t dy, int32_t r) {
    return (dx * dx + dy * dy) <= (r * r);
}

void canvas_draw_rbox(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height,
    size_t radius) {
    if(!canvas || width == 0 || height == 0) return;
    if(radius == 0) {
        canvas_draw_box(canvas, x, y, width, height);
        return;
    }
    int32_t r = (int32_t)radius;
    if(r * 2 > (int32_t)width) r = (int32_t)width / 2;
    if(r * 2 > (int32_t)height) r = (int32_t)height / 2;

    for(int32_t dy = 0; dy < (int32_t)height; dy++) {
        for(int32_t dx = 0; dx < (int32_t)width; dx++) {
            bool draw = true;
            if(dx < r && dy < r) {
                draw = point_in_rounded_corner(r - dx, r - dy, r);
            } else if(dx >= (int32_t)width - r && dy < r) {
                draw = point_in_rounded_corner(dx - ((int32_t)width - r - 1), r - dy, r);
            } else if(dx < r && dy >= (int32_t)height - r) {
                draw = point_in_rounded_corner(r - dx, dy - ((int32_t)height - r - 1), r);
            } else if(dx >= (int32_t)width - r && dy >= (int32_t)height - r) {
                draw = point_in_rounded_corner(
                    dx - ((int32_t)width - r - 1), dy - ((int32_t)height - r - 1), r);
            }
            if(draw) canvas_plot_pixel(canvas, x + dx, y + dy);
        }
    }
}

void canvas_draw_rframe(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height,
    size_t radius) {
    if(!canvas || width == 0 || height == 0) return;
    if(radius == 0) {
        canvas_draw_frame(canvas, x, y, width, height);
        return;
    }
    int32_t r = (int32_t)radius;
    if(r * 2 > (int32_t)width) r = (int32_t)width / 2;
    if(r * 2 > (int32_t)height) r = (int32_t)height / 2;

    int32_t w = (int32_t)width;
    int32_t h = (int32_t)height;
    /* Top and bottom horizontal edges */
    for(int32_t dx = r; dx < w - r; dx++) {
        canvas_plot_pixel(canvas, x + dx, y);
        canvas_plot_pixel(canvas, x + dx, y + h - 1);
    }
    /* Left and right vertical edges */
    for(int32_t dy = r; dy < h - r; dy++) {
        canvas_plot_pixel(canvas, x, y + dy);
        canvas_plot_pixel(canvas, x + w - 1, y + dy);
    }
    /* Midpoint corner arcs */
    int32_t f = 1 - r;
    int32_t ddx = 1;
    int32_t ddy = -2 * r;
    int32_t cx = 0;
    int32_t cy = r;
    while(cx <= cy) {
        canvas_plot_pixel(canvas, x + r - cx, y + r - cy);
        canvas_plot_pixel(canvas, x + r - cy, y + r - cx);
        canvas_plot_pixel(canvas, x + w - 1 - r + cx, y + r - cy);
        canvas_plot_pixel(canvas, x + w - 1 - r + cy, y + r - cx);
        canvas_plot_pixel(canvas, x + r - cx, y + h - 1 - r + cy);
        canvas_plot_pixel(canvas, x + r - cy, y + h - 1 - r + cx);
        canvas_plot_pixel(canvas, x + w - 1 - r + cx, y + h - 1 - r + cy);
        canvas_plot_pixel(canvas, x + w - 1 - r + cy, y + h - 1 - r + cx);
        if(f >= 0) {
            cy--;
            ddy += 2;
            f += ddy;
        }
        cx++;
        ddx += 2;
        f += ddx;
    }
}

void canvas_draw_line(Canvas* canvas, int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
    if(!canvas) return;
    int32_t dx = x2 > x1 ? (x2 - x1) : (x1 - x2);
    int32_t sx = x1 < x2 ? 1 : -1;
    int32_t dy = -(y2 > y1 ? (y2 - y1) : (y1 - y2));
    int32_t sy = y1 < y2 ? 1 : -1;
    int32_t err = dx + dy;
    for(;;) {
        canvas_plot_pixel(canvas, x1, y1);
        if(x1 == x2 && y1 == y2) break;
        int32_t e2 = 2 * err;
        if(e2 >= dy) {
            err += dy;
            x1 += sx;
        }
        if(e2 <= dx) {
            err += dx;
            y1 += sy;
        }
    }
}

void canvas_draw_circle(Canvas* canvas, int32_t x0, int32_t y0, size_t radius) {
    if(!canvas) return;
    int32_t r = (int32_t)radius;
    int32_t f = 1 - r;
    int32_t ddx = 1;
    int32_t ddy = -2 * r;
    int32_t x = 0;
    int32_t y = r;
    canvas_plot_pixel(canvas, x0, y0 + r);
    canvas_plot_pixel(canvas, x0, y0 - r);
    canvas_plot_pixel(canvas, x0 + r, y0);
    canvas_plot_pixel(canvas, x0 - r, y0);
    while(x < y) {
        if(f >= 0) {
            y--;
            ddy += 2;
            f += ddy;
        }
        x++;
        ddx += 2;
        f += ddx;
        canvas_plot_pixel(canvas, x0 + x, y0 + y);
        canvas_plot_pixel(canvas, x0 - x, y0 + y);
        canvas_plot_pixel(canvas, x0 + x, y0 - y);
        canvas_plot_pixel(canvas, x0 - x, y0 - y);
        canvas_plot_pixel(canvas, x0 + y, y0 + x);
        canvas_plot_pixel(canvas, x0 - y, y0 + x);
        canvas_plot_pixel(canvas, x0 + y, y0 - x);
        canvas_plot_pixel(canvas, x0 - y, y0 - x);
    }
}

void canvas_draw_disc(Canvas* canvas, int32_t x0, int32_t y0, size_t radius) {
    if(!canvas) return;
    int32_t r = (int32_t)radius;
    for(int32_t dy = -r; dy <= r; dy++) {
        for(int32_t dx = -r; dx <= r; dx++) {
            if(dx * dx + dy * dy <= r * r) {
                canvas_plot_pixel(canvas, x0 + dx, y0 + dy);
            }
        }
    }
}

void canvas_draw_str(Canvas* canvas, int32_t x, int32_t y, const char* str) {
    if(!canvas || !str) return;
    int32_t cx = x;
    for(const char* p = str; *p; p++) {
        pp_font_draw_glyph(canvas->font, *p, cx, y, plot_cb, canvas);
        cx += pp_font_glyph_advance(canvas->font, *p);
    }
}

void canvas_draw_str_aligned(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    Align horizontal,
    Align vertical,
    const char* str) {
    if(!canvas || !str) return;
    uint16_t w = canvas_string_width(canvas, str);
    int32_t dx = x;
    if(horizontal == AlignCenter)
        dx -= (int32_t)w / 2;
    else if(horizontal == AlignRight)
        dx -= (int32_t)w;

    int32_t cap_h = (canvas->font == FontBigNumbers) ? 14 : 7;
    int32_t baseline = y;
    if(vertical == AlignTop)
        baseline = y + cap_h - 1;
    else if(vertical == AlignCenter)
        baseline = y + (cap_h - 1) / 2;
    else /* AlignBottom */
        baseline = y;

    canvas_draw_str(canvas, dx, baseline, str);
}

void canvas_draw_xbm(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height,
    const uint8_t* bitmap) {
    if(!canvas || !bitmap) return;
    size_t row_bytes = (width + 7) / 8;
    for(size_t r = 0; r < height; r++) {
        for(size_t c = 0; c < width; c++) {
            uint8_t byte = bitmap[r * row_bytes + (c >> 3)];
            if(byte & (1U << (c & 7))) {
                canvas_plot_pixel(canvas, x + (int32_t)c, y + (int32_t)r);
            }
        }
    }
}

void canvas_draw_icon(Canvas* canvas, int32_t x, int32_t y, const Icon* icon) {
    if(!canvas || !icon || !icon->frames || !icon->frames[0]) return;
    canvas_draw_xbm(canvas, x, y, icon->width, icon->height, icon->frames[0]);
}
