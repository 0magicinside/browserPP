#include <gui/elements.h>
#include <gui/modules/widget.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    WidgetElemString = 0,
    WidgetElemMultiline,
    WidgetElemScroll,
    WidgetElemButton,
    WidgetElemIcon,
    WidgetElemRect,
} WidgetElemKind;

struct WidgetElement {
    WidgetElemKind kind;
    int32_t x, y;
    uint8_t width, height, radius;
    bool fill;
    Align horiz, vert;
    Font font;
    char* text;
    const Icon* icon;
    GuiButtonType btn_type;
    ButtonCallback btn_cb;
    void* btn_ctx;

    /* For text scroll */
    size_t scroll_offset;
    size_t total_lines;
};

typedef struct {
    WidgetElement* elems;
    size_t count;
    size_t cap;
} WidgetModel;

struct Widget {
    View* view;
};

static size_t wrap_text_lines(
    Canvas* canvas,
    const char* text,
    size_t max_w,
    char lines_out[][96],
    size_t max_lines) {
    if(!text) return 0;
    size_t line_idx = 0;
    const char* p = text;
    while(*p && line_idx < max_lines) {
        if(*p == '\n') {
            lines_out[line_idx++][0] = '\0';
            p++;
            continue;
        }
        size_t cur_len = 0;
        size_t last_space = (size_t)-1;
        char buf[96];
        while(p[cur_len] && p[cur_len] != '\n' && cur_len < sizeof(buf) - 1) {
            buf[cur_len] = p[cur_len];
            buf[cur_len + 1] = '\0';
            if(p[cur_len] == ' ') last_space = cur_len;
            if(max_w > 0 && canvas_string_width(canvas, buf) > max_w && cur_len > 0) {
                if(last_space != (size_t)-1 && last_space > 0) {
                    cur_len = last_space;
                }
                break;
            }
            cur_len++;
        }
        memcpy(lines_out[line_idx], p, cur_len);
        lines_out[line_idx][cur_len] = '\0';
        line_idx++;
        p += cur_len;
        if(*p == '\n')
            p++;
        else
            while(*p == ' ') p++;
    }
    return line_idx;
}

static void widget_draw_cb(Canvas* canvas, void* model) {
    WidgetModel* m = (WidgetModel*)model;
    if(!m) return;
    canvas_clear(canvas);

    for(size_t i = 0; i < m->count; i++) {
        WidgetElement* e = &m->elems[i];
        canvas_set_color(canvas, ColorBlack);
        switch(e->kind) {
        case WidgetElemString:
            canvas_set_font(canvas, e->font);
            canvas_draw_str_aligned(
                canvas, e->x, e->y, e->horiz, e->vert, e->text ? e->text : "");
            break;
        case WidgetElemMultiline: {
            canvas_set_font(canvas, e->font);
            char lines[16][96];
            size_t avail_w = (e->horiz == AlignLeft && e->x < 124) ? (size_t)(128 - e->x) : 124;
            size_t n = wrap_text_lines(canvas, e->text, avail_w, lines, 16);
            uint8_t lh = canvas_current_font_height(canvas) + 1;
            int32_t total_h = (int32_t)n * lh;
            int32_t sy = e->y;
            if(e->vert == AlignCenter) sy -= total_h / 2;
            else if(e->vert == AlignBottom) sy -= total_h;
            for(size_t r = 0; r < n; r++) {
                canvas_draw_str_aligned(
                    canvas, e->x, sy + (int32_t)r * lh, e->horiz, AlignTop, lines[r]);
            }
            break;
        }
        case WidgetElemScroll: {
            canvas_set_font(canvas, FontSecondary);
            char lines[64][96];
            size_t text_w = e->width > 6 ? (size_t)(e->width - 5) : (size_t)e->width;
            size_t n = wrap_text_lines(canvas, e->text, text_w, lines, 64);
            e->total_lines = n;
            uint8_t lh = 9;
            size_t visible = e->height / lh;
            if(visible == 0) visible = 1;
            if(n > visible && e->scroll_offset > n - visible) e->scroll_offset = n - visible;
            if(n <= visible) e->scroll_offset = 0;

            for(size_t r = 0; r < visible && (e->scroll_offset + r) < n; r++) {
                canvas_draw_str_aligned(
                    canvas,
                    e->x,
                    e->y + (int32_t)r * lh,
                    AlignLeft,
                    AlignTop,
                    lines[e->scroll_offset + r]);
            }
            if(n > visible) {
                elements_scrollbar_pos(
                    canvas,
                    (uint8_t)(e->x + e->width),
                    (uint8_t)e->y,
                    e->height,
                    (uint16_t)e->scroll_offset,
                    (uint16_t)(n - visible + 1));
            }
            break;
        }
        case WidgetElemButton:
            if(e->btn_type == GuiButtonTypeLeft)
                elements_button_left(canvas, e->text);
            else if(e->btn_type == GuiButtonTypeCenter)
                elements_button_center(canvas, e->text);
            else
                elements_button_right(canvas, e->text);
            break;
        case WidgetElemIcon:
            if(e->icon) canvas_draw_icon(canvas, e->x, e->y, e->icon);
            break;
        case WidgetElemRect:
            if(e->fill)
                canvas_draw_rbox(canvas, e->x, e->y, e->width, e->height, e->radius);
            else
                canvas_draw_rframe(canvas, e->x, e->y, e->width, e->height, e->radius);
            break;
        }
    }
}

static bool widget_input_cb(InputEvent* event, void* ctx) {
    Widget* w = (Widget*)ctx;
    WidgetModel* m = (WidgetModel*)view_get_model(w->view);
    if(!m) return false;

    if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
        if(event->key == InputKeyUp || event->key == InputKeyDown) {
            for(size_t i = 0; i < m->count; i++) {
                WidgetElement* e = &m->elems[i];
                if(e->kind == WidgetElemScroll) {
                    if(event->key == InputKeyUp && e->scroll_offset > 0) {
                        e->scroll_offset--;
                        view_commit_model(w->view, true);
                        return true;
                    } else if(event->key == InputKeyDown && e->scroll_offset + 1 < e->total_lines) {
                        e->scroll_offset++;
                        view_commit_model(w->view, true);
                        return true;
                    }
                }
            }
        }
    }

    if(event->type == InputTypeShort || event->type == InputTypeLong) {
        GuiButtonType target;
        if(event->key == InputKeyLeft)
            target = GuiButtonTypeLeft;
        else if(event->key == InputKeyOk)
            target = GuiButtonTypeCenter;
        else if(event->key == InputKeyRight)
            target = GuiButtonTypeRight;
        else
            return false;

        for(size_t i = 0; i < m->count; i++) {
            WidgetElement* e = &m->elems[i];
            if(e->kind == WidgetElemButton && e->btn_type == target && e->btn_cb) {
                ButtonCallback cb = e->btn_cb;
                void* cb_ctx = e->btn_ctx;
                cb(target, event->type, cb_ctx);
                return true;
            }
        }
    }

    return false;
}

static WidgetElement* widget_add_elem(Widget* widget) {
    if(!widget) return NULL;
    WidgetModel* m = (WidgetModel*)view_get_model(widget->view);
    if(!m) return NULL;
    if(m->count >= m->cap) {
        size_t ncap = m->cap ? m->cap * 2 : 16;
        WidgetElement* arr = (WidgetElement*)realloc(m->elems, ncap * sizeof(WidgetElement));
        if(!arr) return NULL;
        m->elems = arr;
        m->cap = ncap;
    }
    WidgetElement* e = &m->elems[m->count++];
    memset(e, 0, sizeof(*e));
    view_commit_model(widget->view, true);
    return e;
}

Widget* widget_alloc(void) {
    Widget* w = (Widget*)calloc(1, sizeof(Widget));
    if(!w) return NULL;
    w->view = view_alloc();
    view_allocate_model(w->view, ViewModelTypeLocking, sizeof(WidgetModel));
    view_set_context(w->view, w);
    view_set_draw_callback(w->view, widget_draw_cb);
    view_set_input_callback(w->view, widget_input_cb);
    return w;
}

void widget_free(Widget* widget) {
    if(!widget) return;
    widget_reset(widget);
    view_free(widget->view);
    free(widget);
}

View* widget_get_view(Widget* widget) {
    return widget ? widget->view : NULL;
}

void widget_reset(Widget* widget) {
    if(!widget) return;
    WidgetModel* m = (WidgetModel*)view_get_model(widget->view);
    if(!m) return;
    for(size_t i = 0; i < m->count; i++) {
        free(m->elems[i].text);
    }
    free(m->elems);
    memset(m, 0, sizeof(*m));
    view_commit_model(widget->view, true);
}

WidgetElement* widget_add_string_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    Align horizontal,
    Align vertical,
    Font font,
    const char* text) {
    WidgetElement* e = widget_add_elem(widget);
    if(!e) return NULL;
    e->kind = WidgetElemString;
    e->x = x;
    e->y = y;
    e->horiz = horizontal;
    e->vert = vertical;
    e->font = font;
    e->text = text ? strdup(text) : strdup("");
    return e;
}

WidgetElement* widget_add_string_multiline_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    Align horizontal,
    Align vertical,
    Font font,
    const char* text) {
    WidgetElement* e = widget_add_elem(widget);
    if(!e) return NULL;
    e->kind = WidgetElemMultiline;
    e->x = x;
    e->y = y;
    e->horiz = horizontal;
    e->vert = vertical;
    e->font = font;
    e->text = text ? strdup(text) : strdup("");
    return e;
}

WidgetElement* widget_add_text_scroll_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    uint8_t width,
    uint8_t height,
    const char* text) {
    WidgetElement* e = widget_add_elem(widget);
    if(!e) return NULL;
    e->kind = WidgetElemScroll;
    e->x = x;
    e->y = y;
    e->width = width;
    e->height = height;
    e->text = text ? strdup(text) : strdup("");
    return e;
}

WidgetElement* widget_add_button_element(
    Widget* widget,
    GuiButtonType button_type,
    const char* text,
    ButtonCallback callback,
    void* context) {
    WidgetElement* e = widget_add_elem(widget);
    if(!e) return NULL;
    e->kind = WidgetElemButton;
    e->btn_type = button_type;
    e->text = text ? strdup(text) : strdup("");
    e->btn_cb = callback;
    e->btn_ctx = context;
    return e;
}

WidgetElement* widget_add_icon_element(Widget* widget, uint8_t x, uint8_t y, const Icon* icon) {
    WidgetElement* e = widget_add_elem(widget);
    if(!e) return NULL;
    e->kind = WidgetElemIcon;
    e->x = x;
    e->y = y;
    e->icon = icon;
    return e;
}

WidgetElement* widget_add_frame_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    uint8_t width,
    uint8_t height,
    uint8_t radius) {
    return widget_add_rect_element(widget, x, y, width, height, radius, false);
}

WidgetElement* widget_add_rect_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    uint8_t width,
    uint8_t height,
    uint8_t radius,
    bool fill) {
    WidgetElement* e = widget_add_elem(widget);
    if(!e) return NULL;
    e->kind = WidgetElemRect;
    e->x = x;
    e->y = y;
    e->width = width;
    e->height = height;
    e->radius = radius;
    e->fill = fill;
    return e;
}
