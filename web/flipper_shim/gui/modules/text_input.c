#include <furi.h>
#include <gui/elements.h>
#include <gui/modules/text_input.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char* header;
    char* text_buffer;
    size_t buffer_size;
    size_t min_len;
    bool clear_default;
    bool edited_since_enter;
    bool uppercase;
    int row;
    int col;
    TextInputCallback callback;
    void* cb_ctx;
    TextInputValidatorCallback validator;
    void* val_ctx;
    FuriString* val_error;
} TextInputModel;

struct TextInput {
    View* view;
};

static TextInput* g_active_text_input = NULL;

static const char* k_rows_lower[3] = {
    "qwertyuiop0123",
    "asdfghjkl_456\b",
    "^zxcvbnm-.789\n",
};

static const char* k_rows_upper[3] = {
    "QWERTYUIOP0123",
    "ASDFGHJKL_456\b",
    "^ZXCVBNM-.789\n",
};

static void ti_enter_cb(void* ctx) {
    TextInput* ti = (TextInput*)ctx;
    g_active_text_input = ti;
    TextInputModel* m = (TextInputModel*)view_get_model(ti->view);
    if(m) {
        m->edited_since_enter = false;
        m->row = 2;
        m->col = 13; /* Start near Save/OK or row 0? Default on Save for fast Enter, D-pad moves cleanly */
        if(m->val_error) furi_string_reset(m->val_error);
        view_commit_model(ti->view, true);
    }
}

static void ti_exit_cb(void* ctx) {
    TextInput* ti = (TextInput*)ctx;
    if(g_active_text_input == ti) g_active_text_input = NULL;
}

static void ti_try_submit(TextInput* ti, TextInputModel* m) {
    if(!m || !m->text_buffer) return;
    if(strlen(m->text_buffer) < m->min_len) {
        if(!m->val_error) m->val_error = furi_string_alloc();
        furi_string_printf(m->val_error, "Min %zu chars", m->min_len);
        return;
    }
    if(m->validator) {
        if(!m->val_error) m->val_error = furi_string_alloc();
        furi_string_reset(m->val_error);
        if(!m->validator(m->text_buffer, m->val_error, m->val_ctx)) {
            return;
        }
    }
    if(m->callback) {
        m->callback(m->cb_ctx);
    }
}

static void ti_type_char(TextInputModel* m, char ch) {
    if(!m || !m->text_buffer || m->buffer_size < 2) return;
    if(m->clear_default && !m->edited_since_enter) {
        m->text_buffer[0] = '\0';
        m->edited_since_enter = true;
    }
    size_t len = strlen(m->text_buffer);
    if(len + 1 < m->buffer_size) {
        m->text_buffer[len] = ch;
        m->text_buffer[len + 1] = '\0';
    }
    if(m->val_error) furi_string_reset(m->val_error);
}

static void ti_backspace(TextInputModel* m) {
    if(!m || !m->text_buffer) return;
    m->edited_since_enter = true;
    size_t len = strlen(m->text_buffer);
    if(len > 0) m->text_buffer[len - 1] = '\0';
    if(m->val_error) furi_string_reset(m->val_error);
}

static void ti_draw_cb(Canvas* canvas, void* model) {
    TextInputModel* m = (TextInputModel*)model;
    if(!m) return;
    canvas_clear(canvas);

    canvas_set_font(canvas, FontSecondary);
    if(m->header && m->header[0]) {
        canvas_draw_str(canvas, 2, 9, m->header);
    }

    /* Input frame */
    elements_slightly_rounded_frame(canvas, 2, 12, 124, 15);
    const char* txt = m->text_buffer ? m->text_buffer : "";
    size_t tlen = strlen(txt);
    /* Tail-fit inside 118px box */
    size_t off = 0;
    while(off < tlen && canvas_string_width(canvas, txt + off) > 112) off++;
    canvas_draw_str(canvas, 6, 22, txt + off);
    int32_t cursor_x = 6 + (int32_t)canvas_string_width(canvas, txt + off) + 1;
    if(cursor_x < 123) canvas_draw_line(canvas, cursor_x, 15, cursor_x, 24);

    if(m->val_error && !furi_string_empty(m->val_error)) {
        canvas_set_color(canvas, ColorBlack);
        canvas_draw_rbox(canvas, 14, 14, 100, 12, 1);
        canvas_set_color(canvas, ColorWhite);
        canvas_draw_str_aligned(
            canvas, 64, 20, AlignCenter, AlignCenter, furi_string_get_cstr(m->val_error));
        canvas_set_color(canvas, ColorBlack);
    }

    /* 3x14 keyboard grid */
    const char** rows = m->uppercase ? k_rows_upper : k_rows_lower;
    for(int r = 0; r < 3; r++) {
        int32_t y = 30 + r * 11;
        for(int c = 0; c < 14; c++) {
            int32_t x = 2 + c * 9;
            char ch = rows[r][c];
            bool sel = (r == m->row && c == m->col);
            if(sel) {
                canvas_set_color(canvas, ColorBlack);
                elements_slightly_rounded_box(canvas, x, y, 8, 10);
                canvas_set_color(canvas, ColorWhite);
            } else {
                canvas_set_color(canvas, ColorBlack);
            }
            char disp[3] = {ch, '\0', '\0'};
            if(ch == '\b') {
                disp[0] = '<';
            } else if(ch == '\n') {
                disp[0] = 'O';
                disp[1] = 'K';
            }
            canvas_draw_str(canvas, x + (ch == '\n' ? 0 : 2), y + 8, disp);
        }
    }
    canvas_set_color(canvas, ColorBlack);
}

static bool ti_input_cb(InputEvent* event, void* ctx) {
    TextInput* ti = (TextInput*)ctx;
    TextInputModel* m = (TextInputModel*)view_get_model(ti->view);
    if(!m) return false;

    if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
        if(event->key == InputKeyUp) {
            m->row = (m->row + 2) % 3;
            view_commit_model(ti->view, true);
            return true;
        } else if(event->key == InputKeyDown) {
            m->row = (m->row + 1) % 3;
            view_commit_model(ti->view, true);
            return true;
        } else if(event->key == InputKeyLeft) {
            m->col = (m->col + 13) % 14;
            view_commit_model(ti->view, true);
            return true;
        } else if(event->key == InputKeyRight) {
            m->col = (m->col + 1) % 14;
            view_commit_model(ti->view, true);
            return true;
        }
    }

    if(event->type == InputTypeShort && event->key == InputKeyOk) {
        const char** rows = m->uppercase ? k_rows_upper : k_rows_lower;
        char ch = rows[m->row][m->col];
        if(ch == '^') {
            m->uppercase = !m->uppercase;
        } else if(ch == '\b') {
            ti_backspace(m);
        } else if(ch == '\n') {
            ti_try_submit(ti, m);
        } else {
            ti_type_char(m, ch);
        }
        view_commit_model(ti->view, true);
        return true;
    }

    if(event->type == InputTypeLong && event->key == InputKeyOk) {
        ti_try_submit(ti, m);
        view_commit_model(ti->view, true);
        return true;
    }

    if(event->type == InputTypeLong && event->key == InputKeyBack) {
        ti_backspace(m);
        view_commit_model(ti->view, true);
        return true;
    }

    return false;
}

TextInput* text_input_alloc(void) {
    TextInput* ti = (TextInput*)calloc(1, sizeof(TextInput));
    if(!ti) return NULL;
    ti->view = view_alloc();
    view_allocate_model(ti->view, ViewModelTypeLocking, sizeof(TextInputModel));
    view_set_context(ti->view, ti);
    view_set_draw_callback(ti->view, ti_draw_cb);
    view_set_input_callback(ti->view, ti_input_cb);
    view_set_enter_callback(ti->view, ti_enter_cb);
    view_set_exit_callback(ti->view, ti_exit_cb);
    return ti;
}

void text_input_free(TextInput* ti) {
    if(!ti) return;
    if(g_active_text_input == ti) g_active_text_input = NULL;
    text_input_reset(ti);
    view_free(ti->view);
    free(ti);
}

View* text_input_get_view(TextInput* ti) {
    return ti ? ti->view : NULL;
}

void text_input_reset(TextInput* ti) {
    if(!ti) return;
    TextInputModel* m = (TextInputModel*)view_get_model(ti->view);
    if(!m) return;
    free(m->header);
    if(m->val_error) furi_string_free(m->val_error);
    memset(m, 0, sizeof(*m));
    view_commit_model(ti->view, true);
}

void text_input_set_header_text(TextInput* ti, const char* text) {
    if(!ti) return;
    TextInputModel* m = (TextInputModel*)view_get_model(ti->view);
    if(!m) return;
    free(m->header);
    m->header = text ? strdup(text) : NULL;
    view_commit_model(ti->view, true);
}

void text_input_set_minimum_length(TextInput* ti, size_t minimum_length) {
    if(!ti) return;
    TextInputModel* m = (TextInputModel*)view_get_model(ti->view);
    if(m) m->min_len = minimum_length;
}

void text_input_set_result_callback(
    TextInput* ti,
    TextInputCallback callback,
    void* callback_context,
    char* text_buffer,
    size_t text_buffer_size,
    bool clear_default_text) {
    if(!ti) return;
    TextInputModel* m = (TextInputModel*)view_get_model(ti->view);
    if(!m) return;
    m->callback = callback;
    m->cb_ctx = callback_context;
    m->text_buffer = text_buffer;
    m->buffer_size = text_buffer_size;
    m->clear_default = clear_default_text;
    m->edited_since_enter = false;
    view_commit_model(ti->view, true);
}

void text_input_set_validator(
    TextInput* ti,
    TextInputValidatorCallback callback,
    void* callback_context) {
    if(!ti) return;
    TextInputModel* m = (TextInputModel*)view_get_model(ti->view);
    if(!m) return;
    m->validator = callback;
    m->val_ctx = callback_context;
}

bool pp_text_input_is_active(void) {
    return g_active_text_input != NULL;
}

void pp_text_input_inject_char(char ch) {
    if(!g_active_text_input) return;
    TextInputModel* m = (TextInputModel*)view_get_model(g_active_text_input->view);
    if(ch >= 0x20 && ch <= 0x7E) {
        ti_type_char(m, ch);
        view_commit_model(g_active_text_input->view, true);
    }
}

void pp_text_input_inject_backspace(void) {
    if(!g_active_text_input) return;
    TextInputModel* m = (TextInputModel*)view_get_model(g_active_text_input->view);
    ti_backspace(m);
    view_commit_model(g_active_text_input->view, true);
}

void pp_text_input_inject_submit(void) {
    if(!g_active_text_input) return;
    TextInputModel* m = (TextInputModel*)view_get_model(g_active_text_input->view);
    ti_try_submit(g_active_text_input, m);
    view_commit_model(g_active_text_input->view, true);
}
