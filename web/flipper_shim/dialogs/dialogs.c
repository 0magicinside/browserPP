#include <ctype.h>
#include <dialogs/dialogs.h>
#include <furi.h>
#include <gui/elements.h>
#include <storage/storage.h>
#include <stdlib.h>
#include <string.h>

struct DialogsApp {
    int unused;
};

struct DialogMessage {
    char* header;
    uint8_t header_x, header_y;
    Align header_h, header_v;

    char* text;
    uint8_t text_x, text_y;
    Align text_h, text_v;

    char* btn_left;
    char* btn_center;
    char* btn_right;

    const Icon* icon;
    uint8_t icon_x, icon_y;
};

typedef enum {
    ActiveDialogNone = 0,
    ActiveDialogMessage = 1,
    ActiveDialogFileBrowser = 2,
} ActiveDialogKind;

typedef struct {
    char* name;
    bool is_dir;
    bool is_parent;
} BrowserItem;

static DialogsApp g_dialogs_singleton = {0};
static ActiveDialogKind g_active_kind = ActiveDialogNone;

/* Active Message state */
static DialogMessage* g_active_msg = NULL;
static DialogMessageAsyncCallback g_msg_cb = NULL;
static void* g_msg_ctx = NULL;

/* Active FileBrowser state */
static char g_fb_dir[256];
static char g_fb_base[256];
static char g_fb_ext[32];
static bool g_fb_hide_dot = true;
static BrowserItem* g_fb_items = NULL;
static size_t g_fb_count = 0;
static size_t g_fb_selected = 0;
static size_t g_fb_scroll = 0;
static size_t g_fb_tick = 0;
static DialogFileBrowserAsyncCallback g_fb_cb = NULL;
static void* g_fb_ctx = NULL;

void* pp_dialogs_get_record(void) {
    return &g_dialogs_singleton;
}

DialogMessage* dialog_message_alloc(void) {
    return (DialogMessage*)calloc(1, sizeof(DialogMessage));
}

void dialog_message_free(DialogMessage* m) {
    if(!m) return;
    free(m->header);
    free(m->text);
    free(m->btn_left);
    free(m->btn_center);
    free(m->btn_right);
    free(m);
}

static DialogMessage* dialog_message_clone(const DialogMessage* src) {
    if(!src) return NULL;
    DialogMessage* dst = dialog_message_alloc();
    if(!dst) return NULL;
    *dst = *src;
    dst->header = src->header ? strdup(src->header) : NULL;
    dst->text = src->text ? strdup(src->text) : NULL;
    dst->btn_left = src->btn_left ? strdup(src->btn_left) : NULL;
    dst->btn_center = src->btn_center ? strdup(src->btn_center) : NULL;
    dst->btn_right = src->btn_right ? strdup(src->btn_right) : NULL;
    return dst;
}

void dialog_message_set_header(
    DialogMessage* m,
    const char* header_text,
    uint8_t x,
    uint8_t y,
    Align horizontal,
    Align vertical) {
    if(!m) return;
    free(m->header);
    m->header = header_text ? strdup(header_text) : NULL;
    m->header_x = x;
    m->header_y = y;
    m->header_h = horizontal;
    m->header_v = vertical;
}

void dialog_message_set_text(
    DialogMessage* m,
    const char* text,
    uint8_t x,
    uint8_t y,
    Align horizontal,
    Align vertical) {
    if(!m) return;
    free(m->text);
    m->text = text ? strdup(text) : NULL;
    m->text_x = x;
    m->text_y = y;
    m->text_h = horizontal;
    m->text_v = vertical;
}

void dialog_message_set_buttons(
    DialogMessage* m,
    const char* left_text,
    const char* center_text,
    const char* right_text) {
    if(!m) return;
    free(m->btn_left);
    free(m->btn_center);
    free(m->btn_right);
    m->btn_left = left_text ? strdup(left_text) : NULL;
    m->btn_center = center_text ? strdup(center_text) : NULL;
    m->btn_right = right_text ? strdup(right_text) : NULL;
}

void dialog_message_set_icon(DialogMessage* m, const Icon* icon, uint8_t x, uint8_t y) {
    if(!m) return;
    m->icon = icon;
    m->icon_x = x;
    m->icon_y = y;
}

void dialog_message_show_async(
    DialogsApp* dialogs,
    const DialogMessage* message,
    DialogMessageAsyncCallback callback,
    void* context) {
    (void)dialogs;
    if(g_active_msg) dialog_message_free(g_active_msg);
    g_active_msg = dialog_message_clone(message);
    g_msg_cb = callback;
    g_msg_ctx = context;
    g_active_kind = ActiveDialogMessage;
}

DialogMessageButton dialog_message_show(DialogsApp* dialogs, const DialogMessage* message) {
    (void)dialogs;
    (void)message;
    FURI_LOG_W("Dialogs", "Sync dialog_message_show called unexpectedly in single-threaded WASM");
    return DialogMessageButtonCenter;
}

void dialog_file_browser_set_basic_options(
    DialogsFileBrowserOptions* options,
    const char* extension,
    const Icon* icon) {
    if(!options) return;
    memset(options, 0, sizeof(*options));
    options->extension = extension;
    options->icon = icon;
    options->hide_dot_files = true;
}

static bool ext_matches(const char* fname, const char* ext) {
    if(!ext || !*ext || strcmp(ext, "*") == 0) return true;
    const char* dot = strrchr(fname, '.');
    if(!dot) return false;
    const char* e = (ext[0] == '.') ? ext : NULL;
    if(e) return strcasecmp(dot, e) == 0;
    return strcasecmp(dot + 1, ext) == 0;
}

static int fb_item_cmp(const void* a, const void* b) {
    const BrowserItem* ia = (const BrowserItem*)a;
    const BrowserItem* ib = (const BrowserItem*)b;
    if(ia->is_parent != ib->is_parent) return ia->is_parent ? -1 : 1;
    if(ia->is_dir != ib->is_dir) return ia->is_dir ? -1 : 1;
    return strcasecmp(ia->name, ib->name);
}

static void fb_free_items(void) {
    for(size_t i = 0; i < g_fb_count; i++) free(g_fb_items[i].name);
    free(g_fb_items);
    g_fb_items = NULL;
    g_fb_count = 0;
}

static void fb_scan_dir(const char* highlight_name) {
    fb_free_items();
    g_fb_selected = 0;
    g_fb_scroll = 0;

    Storage* st = pp_vfs_get_storage();
    File* dir = storage_file_alloc(st);
    size_t cap = 16;
    g_fb_items = (BrowserItem*)calloc(cap, sizeof(BrowserItem));
    if(!g_fb_items) {
        storage_file_free(dir);
        return;
    }

    if(strcmp(g_fb_dir, "/") != 0 && strcmp(g_fb_dir, "/ext") != 0 &&
       strcmp(g_fb_dir, g_fb_base) != 0) {
        g_fb_items[g_fb_count].name = strdup("..");
        g_fb_items[g_fb_count].is_dir = true;
        g_fb_items[g_fb_count].is_parent = true;
        g_fb_count++;
    }

    if(storage_dir_open(dir, g_fb_dir)) {
        FileInfo fi;
        char name[128];
        while(storage_dir_read(dir, &fi, name, sizeof(name))) {
            if(g_fb_hide_dot && name[0] == '.') continue;
            bool is_dir = file_info_is_dir(&fi);
            if(!is_dir && !ext_matches(name, g_fb_ext)) continue;
            if(g_fb_count >= cap) {
                size_t ncap = cap * 2;
                BrowserItem* tmp = (BrowserItem*)realloc(g_fb_items, ncap * sizeof(BrowserItem));
                if(!tmp) break;
                g_fb_items = tmp;
                cap = ncap;
            }
            char* dup = strdup(name);
            if(!dup) break;
            g_fb_items[g_fb_count].name = dup;
            g_fb_items[g_fb_count].is_dir = is_dir;
            g_fb_items[g_fb_count].is_parent = false;
            g_fb_count++;
        }
        storage_dir_close(dir);
    }
    storage_file_free(dir);

    if(g_fb_count > 1) {
        qsort(g_fb_items, g_fb_count, sizeof(BrowserItem), fb_item_cmp);
    }

    if(highlight_name && *highlight_name) {
        for(size_t i = 0; i < g_fb_count; i++) {
            if(strcmp(g_fb_items[i].name, highlight_name) == 0) {
                g_fb_selected = i;
                break;
            }
        }
    } else if(g_fb_count > 1 && g_fb_items[0].is_parent) {
        g_fb_selected = 1;
    }
}

void dialog_file_browser_show_async(
    DialogsApp* dialogs,
    const FuriString* start_path,
    const DialogsFileBrowserOptions* options,
    DialogFileBrowserAsyncCallback callback,
    void* context) {
    (void)dialogs;
    const char* sp = start_path ? furi_string_get_cstr(start_path) : "/ext";
    if(!sp || !*sp) sp = "/ext";

    snprintf(
        g_fb_base,
        sizeof(g_fb_base),
        "%s",
        (options && options->base_path && *options->base_path) ? options->base_path : "/ext");
    snprintf(
        g_fb_ext,
        sizeof(g_fb_ext),
        "%s",
        (options && options->extension) ? options->extension : "");
    g_fb_hide_dot = options ? options->hide_dot_files : true;

    Storage* st = pp_vfs_get_storage();
    char highlight[128] = "";
    if(storage_dir_exists(st, sp)) {
        snprintf(g_fb_dir, sizeof(g_fb_dir), "%s", sp);
    } else {
        const char* slash = strrchr(sp, '/');
        if(slash && slash != sp) {
            size_t dlen = (size_t)(slash - sp);
            if(dlen >= sizeof(g_fb_dir)) dlen = sizeof(g_fb_dir) - 1;
            memcpy(g_fb_dir, sp, dlen);
            g_fb_dir[dlen] = '\0';
            snprintf(highlight, sizeof(highlight), "%s", slash + 1);
            if(!storage_dir_exists(st, g_fb_dir)) {
                snprintf(g_fb_dir, sizeof(g_fb_dir), "%s", g_fb_base);
                highlight[0] = '\0';
            }
        } else {
            snprintf(g_fb_dir, sizeof(g_fb_dir), "%s", g_fb_base);
        }
    }

    g_fb_cb = callback;
    g_fb_ctx = context;
    g_fb_tick = 0;
    fb_scan_dir(highlight);
    g_active_kind = ActiveDialogFileBrowser;
}

bool dialog_file_browser_show(
    DialogsApp* dialogs,
    FuriString* result_path,
    const FuriString* start_path,
    const DialogsFileBrowserOptions* options) {
    (void)dialogs;
    (void)result_path;
    (void)start_path;
    (void)options;
    FURI_LOG_W("Dialogs", "Sync dialog_file_browser_show called unexpectedly in single-threaded WASM");
    return false;
}

bool pp_dialogs_is_active(void) {
    return g_active_kind != ActiveDialogNone;
}

void pp_dialogs_tick(void) {
    if(g_active_kind == ActiveDialogFileBrowser) g_fb_tick++;
}

void pp_dialogs_draw(Canvas* canvas) {
    if(g_active_kind == ActiveDialogMessage && g_active_msg) {
        DialogMessage* m = g_active_msg;
        canvas_clear(canvas);
        if(m->icon) canvas_draw_icon(canvas, m->icon_x, m->icon_y, m->icon);
        if(m->header) {
            canvas_set_font(canvas, FontPrimary);
            canvas_draw_str_aligned(
                canvas, m->header_x, m->header_y, m->header_h, m->header_v, m->header);
        }
        if(m->text) {
            canvas_set_font(canvas, FontSecondary);
            elements_multiline_text_aligned(
                canvas, m->text_x, m->text_y, m->text_h, m->text_v, m->text);
        }
        if(m->btn_left) elements_button_left(canvas, m->btn_left);
        if(m->btn_center) elements_button_center(canvas, m->btn_center);
        if(m->btn_right) elements_button_right(canvas, m->btn_right);
        return;
    }

    if(g_active_kind == ActiveDialogFileBrowser) {
        canvas_clear(canvas);
        /* Header strip */
        canvas_set_font(canvas, FontSecondary);
        canvas_set_color(canvas, ColorBlack);
        canvas_draw_box(canvas, 0, 0, 128, 11);
        canvas_set_color(canvas, ColorWhite);
        const char* disp_dir = strrchr(g_fb_dir, '/');
        disp_dir = (disp_dir && disp_dir[1]) ? (disp_dir + 1) : g_fb_dir;
        char hdr[40];
        snprintf(hdr, sizeof(hdr), "Files: %s", disp_dir);
        canvas_draw_str(canvas, 3, 8, hdr);
        canvas_set_color(canvas, ColorBlack);

        if(g_fb_count == 0) {
            canvas_draw_str_aligned(canvas, 64, 34, AlignCenter, AlignCenter, "(empty folder)");
            elements_button_left(canvas, "Back");
            return;
        }

        size_t visible = 4;
        if(g_fb_selected < g_fb_scroll) g_fb_scroll = g_fb_selected;
        if(g_fb_selected >= g_fb_scroll + visible) g_fb_scroll = g_fb_selected - visible + 1;

        for(size_t i = 0; i < visible && (g_fb_scroll + i) < g_fb_count; i++) {
            size_t idx = g_fb_scroll + i;
            int32_t y = 13 + (int32_t)i * 12;
            bool sel = (idx == g_fb_selected);
            if(sel) {
                canvas_set_color(canvas, ColorBlack);
                elements_slightly_rounded_box(canvas, 1, y, 121, 12);
                canvas_set_color(canvas, ColorWhite);
            } else {
                canvas_set_color(canvas, ColorBlack);
            }
            const char* tag = g_fb_items[idx].is_dir ? "[D] " : "    ";
            char row[140];
            snprintf(row, sizeof(row), "%s%s", tag, g_fb_items[idx].name);
            elements_scrollable_text_line(canvas, 4, y + 9, 115, row, sel ? g_fb_tick : 0, !sel);
        }
        canvas_set_color(canvas, ColorBlack);
        if(g_fb_count > visible) {
            elements_scrollbar_pos(
                canvas, 128, 13, 49, (uint16_t)g_fb_selected, (uint16_t)g_fb_count);
        }
    }
}

static void fb_finish(bool selected, const char* path) {
    DialogFileBrowserAsyncCallback cb = g_fb_cb;
    void* ctx = g_fb_ctx;
    char out_copy[384];
    snprintf(out_copy, sizeof(out_copy), "%s", path ? path : "");
    g_active_kind = ActiveDialogNone;
    g_fb_cb = NULL;
    g_fb_ctx = NULL;
    fb_free_items();
    if(cb) cb(selected, out_copy, ctx);
}

static void fb_go_parent(void) {
    if(strcmp(g_fb_dir, g_fb_base) == 0 || strcmp(g_fb_dir, "/ext") == 0 ||
       strcmp(g_fb_dir, "/") == 0) {
        fb_finish(false, "");
        return;
    }
    const char* slash = strrchr(g_fb_dir, '/');
    char prev_child[128] = "";
    if(slash && slash != g_fb_dir) {
        snprintf(prev_child, sizeof(prev_child), "%s", slash + 1);
        g_fb_dir[slash - g_fb_dir] = '\0';
    } else {
        snprintf(g_fb_dir, sizeof(g_fb_dir), "/ext");
    }
    fb_scan_dir(prev_child);
}

bool pp_dialogs_input(InputEvent* event) {
    if(g_active_kind == ActiveDialogMessage && g_active_msg) {
        if(event->type != InputTypeShort) return true;
        DialogMessageButton res = DialogMessageButtonBack;
        bool resolve = false;
        if(event->key == InputKeyLeft && g_active_msg->btn_left) {
            res = DialogMessageButtonLeft;
            resolve = true;
        } else if(event->key == InputKeyOk && g_active_msg->btn_center) {
            res = DialogMessageButtonCenter;
            resolve = true;
        } else if(event->key == InputKeyRight && g_active_msg->btn_right) {
            res = DialogMessageButtonRight;
            resolve = true;
        } else if(event->key == InputKeyBack) {
            res = DialogMessageButtonBack;
            resolve = true;
        }
        if(resolve) {
            DialogMessageAsyncCallback cb = g_msg_cb;
            void* ctx = g_msg_ctx;
            dialog_message_free(g_active_msg);
            g_active_msg = NULL;
            g_msg_cb = NULL;
            g_msg_ctx = NULL;
            g_active_kind = ActiveDialogNone;
            if(cb) cb(res, ctx);
        }
        return true;
    }

    if(g_active_kind == ActiveDialogFileBrowser) {
        if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
            if(event->key == InputKeyUp && g_fb_count > 0) {
                g_fb_selected = (g_fb_selected == 0) ? (g_fb_count - 1) : (g_fb_selected - 1);
                g_fb_tick = 0;
                return true;
            } else if(event->key == InputKeyDown && g_fb_count > 0) {
                g_fb_selected = (g_fb_selected + 1 < g_fb_count) ? (g_fb_selected + 1) : 0;
                g_fb_tick = 0;
                return true;
            }
        }
        if(event->type == InputTypeShort && event->key == InputKeyOk && g_fb_count > 0) {
            BrowserItem* it = &g_fb_items[g_fb_selected];
            if(it->is_parent) {
                fb_go_parent();
            } else if(it->is_dir) {
                char next[256];
                snprintf(
                    next,
                    sizeof(next),
                    "%s/%s",
                    strcmp(g_fb_dir, "/") == 0 ? "" : g_fb_dir,
                    it->name);
                snprintf(g_fb_dir, sizeof(g_fb_dir), "%s", next);
                fb_scan_dir(NULL);
            } else {
                char chosen[384];
                snprintf(
                    chosen,
                    sizeof(chosen),
                    "%s/%s",
                    strcmp(g_fb_dir, "/") == 0 ? "" : g_fb_dir,
                    it->name);
                fb_finish(true, chosen);
            }
            return true;
        }
        if(event->type == InputTypeShort && event->key == InputKeyBack) {
            fb_go_parent();
            return true;
        }
        return true;
    }
    return false;
}
