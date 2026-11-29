#pragma once
#include <core/string.h>
#include <gui/canvas.h>
#include <input/input.h>
#include <stdbool.h>
#include <stdint.h>

#define RECORD_DIALOGS "dialogs"

typedef struct DialogsApp DialogsApp;
typedef struct DialogMessage DialogMessage;

typedef enum {
    DialogMessageButtonBack = 0,
    DialogMessageButtonLeft,
    DialogMessageButtonCenter,
    DialogMessageButtonRight,
} DialogMessageButton;

typedef struct {
    const char* extension;
    const Icon* icon;
    bool skip_assets;
    bool hide_dot_files;
    bool hide_ext;
    void* item_loader_callback;
    void* item_loader_context;
    const char* base_path;
} DialogsFileBrowserOptions;

DialogMessage* dialog_message_alloc(void);
void dialog_message_free(DialogMessage* message);
void dialog_message_set_header(
    DialogMessage* message,
    const char* header_text,
    uint8_t x,
    uint8_t y,
    Align horizontal,
    Align vertical);
void dialog_message_set_text(
    DialogMessage* message,
    const char* text,
    uint8_t x,
    uint8_t y,
    Align horizontal,
    Align vertical);
void dialog_message_set_buttons(
    DialogMessage* message,
    const char* left_text,
    const char* center_text,
    const char* right_text);
void dialog_message_set_icon(
    DialogMessage* message,
    const Icon* icon,
    uint8_t x,
    uint8_t y);

DialogMessageButton dialog_message_show(DialogsApp* dialogs, const DialogMessage* message);

void dialog_file_browser_set_basic_options(
    DialogsFileBrowserOptions* options,
    const char* extension,
    const Icon* icon);

bool dialog_file_browser_show(
    DialogsApp* dialogs,
    FuriString* result_path,
    const FuriString* start_path,
    const DialogsFileBrowserOptions* options);

/* Non-blocking async dialog APIs for single-threaded browser WASM */
typedef void (*DialogMessageAsyncCallback)(DialogMessageButton result, void* context);
typedef void (*DialogFileBrowserAsyncCallback)(
    bool selected,
    const char* path,
    void* context);

void dialog_message_show_async(
    DialogsApp* dialogs,
    const DialogMessage* message,
    DialogMessageAsyncCallback callback,
    void* context);

void dialog_file_browser_show_async(
    DialogsApp* dialogs,
    const FuriString* start_path,
    const DialogsFileBrowserOptions* options,
    DialogFileBrowserAsyncCallback callback,
    void* context);

/* Dispatcher hooks used by gui / view_dispatcher */
bool pp_dialogs_is_active(void);
void pp_dialogs_draw(Canvas* canvas);
bool pp_dialogs_input(InputEvent* event);
void pp_dialogs_tick(void);
