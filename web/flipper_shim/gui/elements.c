#include <gui/elements.h>
#include <string.h>

extern void pp_canvas_set_clip_x(Canvas* canvas, int32_t x0, int32_t x1);
extern void pp_canvas_reset_clip(Canvas* canvas);

void elements_frame(Canvas* canvas, int32_t x, int32_t y, size_t width, size_t height) {
    if(!canvas || width < 3 || height < 3) return;
    canvas_draw_rframe(canvas, x, y, width, height, 1);
    /* Right + bottom drop-shadow pixels like Flipper UI frames */
    canvas_draw_line(
        canvas, x + 2, y + (int32_t)height, x + (int32_t)width, y + (int32_t)height);
    canvas_draw_line(
        canvas, x + (int32_t)width, y + 2, x + (int32_t)width, y + (int32_t)height);
}

void elements_slightly_rounded_box(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height) {
    if(!canvas || width < 2 || height < 2) return;
    canvas_draw_rbox(canvas, x, y, width, height, 1);
}

void elements_slightly_rounded_frame(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height) {
    if(!canvas || width < 2 || height < 2) return;
    canvas_draw_rframe(canvas, x, y, width, height, 1);
}

void elements_bold_rounded_frame(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    size_t height) {
    if(!canvas || width < 4 || height < 4) return;
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_rbox(canvas, x, y, width, height, 2);
    canvas_set_color(canvas, ColorBlack);
    canvas_draw_rframe(canvas, x, y, width, height, 2);
    canvas_draw_rframe(canvas, x + 1, y + 1, width - 2, height - 2, 1);
}

void elements_button_left(Canvas* canvas, const char* str) {
    if(!canvas || !str || !*str) return;
    canvas_set_font(canvas, FontSecondary);
    uint16_t str_w = canvas_string_width(canvas, str);
    size_t btn_w = (size_t)str_w + 13;
    if(btn_w > 58) btn_w = 58;
    int32_t x = 0;
    int32_t y = 52;
    canvas_set_color(canvas, ColorBlack);
    elements_slightly_rounded_box(canvas, x, y, btn_w, 12);
    canvas_set_color(canvas, ColorWhite);
    /* Left arrow 4x7 */
    for(int r = 0; r < 4; r++) {
        canvas_draw_line(canvas, x + 4 + r, y + 6 - r, x + 4 + r, y + 6 + r);
    }
    canvas_draw_str(canvas, x + 10, y + 9, str);
    canvas_set_color(canvas, ColorBlack);
}

void elements_button_right(Canvas* canvas, const char* str) {
    if(!canvas || !str || !*str) return;
    canvas_set_font(canvas, FontSecondary);
    uint16_t str_w = canvas_string_width(canvas, str);
    size_t btn_w = (size_t)str_w + 13;
    if(btn_w > 58) btn_w = 58;
    int32_t x = CANVAS_WIDTH - (int32_t)btn_w;
    int32_t y = 52;
    canvas_set_color(canvas, ColorBlack);
    elements_slightly_rounded_box(canvas, x, y, btn_w, 12);
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_str(canvas, x + 3, y + 9, str);
    /* Right arrow */
    int32_t ax = x + (int32_t)btn_w - 4;
    for(int r = 0; r < 4; r++) {
        canvas_draw_line(canvas, ax - r, y + 6 - r, ax - r, y + 6 + r);
    }
    canvas_set_color(canvas, ColorBlack);
}

void elements_button_center(Canvas* canvas, const char* str) {
    if(!canvas || !str || !*str) return;
    canvas_set_font(canvas, FontSecondary);
    uint16_t str_w = canvas_string_width(canvas, str);
    size_t btn_w = (size_t)str_w + 14;
    int32_t x = (CANVAS_WIDTH - (int32_t)btn_w) / 2;
    int32_t y = 52;
    canvas_set_color(canvas, ColorBlack);
    elements_slightly_rounded_box(canvas, x, y, btn_w, 12);
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_disc(canvas, x + 6, y + 6, 2);
    canvas_draw_str(canvas, x + 11, y + 9, str);
    canvas_set_color(canvas, ColorBlack);
}

void elements_scrollbar_pos(
    Canvas* canvas,
    uint8_t x,
    uint8_t y,
    uint8_t height,
    uint16_t pos,
    uint16_t count) {
    if(!canvas || count <= 1 || height < 4) return;
    canvas_set_color(canvas, ColorBlack);
    int32_t bx = (x >= 3) ? ((int32_t)x - 3) : 0;
    int32_t mid_x = bx + 1;
    for(int32_t py = y; py < (int32_t)y + (int32_t)height; py += 2) {
        canvas_draw_dot(canvas, mid_x, py);
    }
    int32_t thumb_h = (int32_t)height / (int32_t)count;
    if(thumb_h < 4) thumb_h = 4;
    if(thumb_h > (int32_t)height) thumb_h = (int32_t)height;
    uint16_t clamped_pos = pos >= count ? (uint16_t)(count - 1) : pos;
    int32_t track = (int32_t)height - thumb_h;
    int32_t thumb_y = (int32_t)y + (track * (int32_t)clamped_pos) / (int32_t)(count - 1);
    canvas_draw_box(canvas, bx, thumb_y, 3, (size_t)thumb_h);
}

void elements_scrollbar(Canvas* canvas, uint16_t pos, uint16_t count) {
    elements_scrollbar_pos(canvas, 128, 0, CANVAS_HEIGHT, pos, count);
}

void elements_string_fit_width(Canvas* canvas, FuriString* string, uint8_t width) {
    if(!canvas || !string) return;
    if(canvas_string_width(canvas, furi_string_get_cstr(string)) <= width) return;
    size_t len = furi_string_size(string);
    uint16_t ell_w = canvas_string_width(canvas, "..");
    if(width <= ell_w) {
        furi_string_set_str(string, "..");
        return;
    }
    while(len > 0) {
        len--;
        furi_string_left(string, len);
        FuriString* tmp = furi_string_alloc_printf("%s..", furi_string_get_cstr(string));
        uint16_t w = canvas_string_width(canvas, furi_string_get_cstr(tmp));
        furi_string_free(tmp);
        if(w <= width) {
            furi_string_cat_str(string, "..");
            return;
        }
    }
}

static void draw_multiline_core(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    Align horizontal,
    Align vertical,
    const char* text) {
    if(!canvas || !text) return;
    /* Count lines first */
    size_t line_count = 1;
    for(const char* p = text; *p; p++) {
        if(*p == '\n') line_count++;
    }
    uint8_t line_h = canvas_current_font_height(canvas) + 1;
    int32_t total_h = (int32_t)line_count * line_h;
    int32_t start_y = y;
    if(vertical == AlignCenter)
        start_y = y - total_h / 2;
    else if(vertical == AlignBottom)
        start_y = y - total_h;

    const char* p = text;
    size_t row = 0;
    while(p) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[128];
        if(len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        int32_t ly = start_y + (int32_t)row * line_h;
        if(horizontal == AlignLeft && vertical == AlignTop) {
            canvas_draw_str_aligned(canvas, x, ly, AlignLeft, AlignTop, line);
        } else {
            canvas_draw_str_aligned(canvas, x, ly, horizontal, AlignTop, line);
        }
        row++;
        p = nl ? (nl + 1) : NULL;
    }
}

void elements_multiline_text(Canvas* canvas, int32_t x, int32_t y, const char* text) {
    /* On Flipper, elements_multiline_text draws lines starting with baseline y */
    if(!canvas || !text) return;
    uint8_t line_h = canvas_current_font_height(canvas) + 1;
    const char* p = text;
    int32_t cy = y;
    while(p) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[128];
        if(len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        canvas_draw_str(canvas, x, cy, line);
        cy += line_h;
        p = nl ? (nl + 1) : NULL;
    }
}

void elements_multiline_text_aligned(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    Align horizontal,
    Align vertical,
    const char* text) {
    draw_multiline_core(canvas, x, y, horizontal, vertical, text);
}

void(elements_scrollable_text_line)(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    const char* string,
    size_t scroll_counter,
    bool ellipsis) {
    if(!canvas || !string) return;
    uint16_t str_w = canvas_string_width(canvas, string);
    if(str_w <= width) {
        canvas_draw_str(canvas, x, y, string);
        return;
    }

    if(ellipsis && scroll_counter == 0) {
        FuriString* s = furi_string_alloc_set_str(string);
        elements_string_fit_width(canvas, s, (uint8_t)width);
        canvas_draw_str(canvas, x, y, furi_string_get_cstr(s));
        furi_string_free(s);
        return;
    }

    /* Smooth ping-pong horizontal pixel scroll within [x, x + width) */
    int32_t overflow = (int32_t)str_w - (int32_t)width + 4;
    if(overflow <= 0) overflow = 1;
    int32_t period = overflow * 2 + 12;
    int32_t step = (int32_t)(scroll_counter % (size_t)period);
    int32_t shift = 0;
    if(step < 6)
        shift = 0;
    else if(step < 6 + overflow)
        shift = step - 6;
    else if(step < 12 + overflow)
        shift = overflow;
    else
        shift = period - step;

    pp_canvas_set_clip_x(canvas, x, x + (int32_t)width);
    canvas_draw_str(canvas, x - shift, y, string);
    pp_canvas_reset_clip(canvas);
}

void elements_scrollable_text_line_str(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    size_t width,
    const FuriString* string,
    size_t scroll_counter,
    bool ellipsis) {
    (elements_scrollable_text_line)(
        canvas, x, y, width, furi_string_get_cstr(string), scroll_counter, ellipsis);
}
