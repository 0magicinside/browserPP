#include <furi.h>
#include <gui/elements.h>
#include <gui/modules/submenu.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char* label;
    uint32_t index;
    SubmenuItemCallback callback;
    void* context;
    bool locked;
    char* locked_message;
} SubmenuItem;

typedef struct {
    char* header;
    SubmenuItem* items;
    size_t count;
    size_t cap;
    size_t selected;
    size_t scroll_offset;
    size_t scroll_counter;
} SubmenuModel;

struct Submenu {
    View* view;
    FuriTimer* timer;
};

static void submenu_timer_cb(void* ctx) {
    Submenu* sm = (Submenu*)ctx;
    SubmenuModel* m = (SubmenuModel*)view_get_model(sm->view);
    if(m) {
        m->scroll_counter++;
        view_commit_model(sm->view, true);
    }
}

static void submenu_enter_cb(void* ctx) {
    Submenu* sm = (Submenu*)ctx;
    SubmenuModel* m = (SubmenuModel*)view_get_model(sm->view);
    if(m) {
        m->scroll_counter = 0;
        view_commit_model(sm->view, false);
    }
    if(sm->timer) furi_timer_start(sm->timer, 150);
}

static void submenu_exit_cb(void* ctx) {
    Submenu* sm = (Submenu*)ctx;
    if(sm->timer) furi_timer_stop(sm->timer);
}

static void submenu_draw_cb(Canvas* canvas, void* model) {
    SubmenuModel* m = (SubmenuModel*)model;
    if(!m) return;
    canvas_clear(canvas);

    size_t item_h = 12;
    size_t top_y = 2;
    if(m->header && m->header[0]) {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str(canvas, 4, 10, m->header);
        top_y = 14;
    }

    size_t items_on_screen = (CANVAS_HEIGHT - top_y) / item_h;
    if(items_on_screen == 0) items_on_screen = 1;

    if(m->count == 0) return;
    if(m->selected >= m->count) m->selected = m->count - 1;
    if(m->selected < m->scroll_offset) m->scroll_offset = m->selected;
    if(m->selected >= m->scroll_offset + items_on_screen) {
        m->scroll_offset = m->selected - items_on_screen + 1;
    }

    bool show_scroll = m->count > items_on_screen;
    size_t item_w = show_scroll ? 123 : 126;

    canvas_set_font(canvas, FontSecondary);
    for(size_t i = 0; i < items_on_screen && (m->scroll_offset + i) < m->count; i++) {
        size_t idx = m->scroll_offset + i;
        SubmenuItem* it = &m->items[idx];
        int32_t y = (int32_t)(top_y + i * item_h);
        bool sel = (idx == m->selected);
        if(sel) {
            canvas_set_color(canvas, ColorBlack);
            elements_slightly_rounded_box(canvas, 1, y, item_w, item_h);
            canvas_set_color(canvas, ColorWhite);
        } else {
            canvas_set_color(canvas, ColorBlack);
        }
        size_t text_w = item_w - (it->locked ? 16 : 8);
        elements_scrollable_text_line(
            canvas,
            5,
            y + 9,
            text_w,
            it->label ? it->label : "",
            sel ? m->scroll_counter : 0,
            !sel);
        if(it->locked) {
            canvas_draw_str(canvas, (int32_t)(item_w - 8), y + 9, "*");
        }
    }

    canvas_set_color(canvas, ColorBlack);
    if(show_scroll) {
        elements_scrollbar_pos(
            canvas,
            128,
            (uint8_t)top_y,
            (uint8_t)(CANVAS_HEIGHT - top_y),
            (uint16_t)m->selected,
            (uint16_t)m->count);
    }
}

static bool submenu_input_cb(InputEvent* event, void* ctx) {
    Submenu* sm = (Submenu*)ctx;
    SubmenuModel* m = (SubmenuModel*)view_get_model(sm->view);
    if(!m || m->count == 0) return false;

    bool consumed = false;
    if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
        if(event->key == InputKeyUp) {
            m->selected = (m->selected == 0) ? (m->count - 1) : (m->selected - 1);
            m->scroll_counter = 0;
            consumed = true;
        } else if(event->key == InputKeyDown) {
            m->selected = (m->selected + 1 < m->count) ? (m->selected + 1) : 0;
            m->scroll_counter = 0;
            consumed = true;
        }
    }
    if(event->type == InputTypeShort && event->key == InputKeyOk) {
        SubmenuItem it = m->items[m->selected];
        view_commit_model(sm->view, true);
        if(!it.locked && it.callback) {
            it.callback(it.context, it.index);
        }
        return true;
    }
    if(consumed) view_commit_model(sm->view, true);
    return consumed;
}

Submenu* submenu_alloc(void) {
    Submenu* sm = (Submenu*)calloc(1, sizeof(Submenu));
    if(!sm) return NULL;
    sm->view = view_alloc();
    view_allocate_model(sm->view, ViewModelTypeLocking, sizeof(SubmenuModel));
    view_set_context(sm->view, sm);
    view_set_draw_callback(sm->view, submenu_draw_cb);
    view_set_input_callback(sm->view, submenu_input_cb);
    view_set_enter_callback(sm->view, submenu_enter_cb);
    view_set_exit_callback(sm->view, submenu_exit_cb);
    sm->timer = furi_timer_alloc(submenu_timer_cb, FuriTimerTypePeriodic, sm);
    return sm;
}

void submenu_free(Submenu* submenu) {
    if(!submenu) return;
    submenu_reset(submenu);
    furi_timer_free(submenu->timer);
    view_free(submenu->view);
    free(submenu);
}

View* submenu_get_view(Submenu* submenu) {
    return submenu ? submenu->view : NULL;
}

void submenu_reset(Submenu* submenu) {
    if(!submenu) return;
    SubmenuModel* m = (SubmenuModel*)view_get_model(submenu->view);
    if(!m) return;
    free(m->header);
    for(size_t i = 0; i < m->count; i++) {
        free(m->items[i].label);
        free(m->items[i].locked_message);
    }
    free(m->items);
    memset(m, 0, sizeof(*m));
    view_commit_model(submenu->view, true);
}

void submenu_set_header(Submenu* submenu, const char* header) {
    if(!submenu) return;
    SubmenuModel* m = (SubmenuModel*)view_get_model(submenu->view);
    if(!m) return;
    free(m->header);
    m->header = header ? strdup(header) : NULL;
    view_commit_model(submenu->view, true);
}

void submenu_add_lockable_item(
    Submenu* submenu,
    const char* label,
    uint32_t index,
    SubmenuItemCallback callback,
    void* callback_context,
    bool locked,
    const char* locked_message) {
    if(!submenu) return;
    SubmenuModel* m = (SubmenuModel*)view_get_model(submenu->view);
    if(!m) return;
    if(m->count >= m->cap) {
        size_t ncap = m->cap ? m->cap * 2 : 16;
        SubmenuItem* arr = (SubmenuItem*)realloc(m->items, ncap * sizeof(SubmenuItem));
        if(!arr) return;
        m->items = arr;
        m->cap = ncap;
    }
    SubmenuItem* it = &m->items[m->count++];
    it->label = label ? strdup(label) : strdup("");
    it->index = index;
    it->callback = callback;
    it->context = callback_context;
    it->locked = locked;
    it->locked_message = locked_message ? strdup(locked_message) : NULL;
    view_commit_model(submenu->view, true);
}

void submenu_add_item(
    Submenu* submenu,
    const char* label,
    uint32_t index,
    SubmenuItemCallback callback,
    void* callback_context) {
    submenu_add_lockable_item(submenu, label, index, callback, callback_context, false, NULL);
}

void submenu_set_selected_item(Submenu* submenu, uint32_t index) {
    if(!submenu) return;
    SubmenuModel* m = (SubmenuModel*)view_get_model(submenu->view);
    if(!m) return;
    for(size_t i = 0; i < m->count; i++) {
        if(m->items[i].index == index) {
            m->selected = i;
            break;
        }
    }
    m->scroll_counter = 0;
    view_commit_model(submenu->view, true);
}

void submenu_set_orientation(Submenu* submenu, int orientation) {
    (void)submenu;
    (void)orientation;
}
