#pragma once
#include <gui/canvas.h>
#include <input/input.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VIEW_NONE 0xFFFFFFFFU
#define VIEW_IGNORE 0xFFFFFFFEU

typedef struct View View;

typedef enum {
    ViewModelTypeLockFree = 0,
    ViewModelTypeLocking = 1,
} ViewModelType;

typedef void (*ViewDrawCallback)(Canvas* canvas, void* model);
typedef bool (*ViewInputCallback)(InputEvent* event, void* context);
typedef bool (*ViewCustomCallback)(uint32_t event, void* context);
typedef uint32_t (*ViewPreviousCallback)(void* context);
typedef void (*ViewCallback)(void* context);

View* view_alloc(void);
void view_free(View* view);
void view_set_context(View* view, void* context);
void view_set_draw_callback(View* view, ViewDrawCallback callback);
void view_set_input_callback(View* view, ViewInputCallback callback);
void view_set_custom_callback(View* view, ViewCustomCallback callback);
void view_set_previous_callback(View* view, ViewPreviousCallback callback);
void view_set_enter_callback(View* view, ViewCallback callback);
void view_set_exit_callback(View* view, ViewCallback callback);

void view_allocate_model(View* view, ViewModelType type, size_t size);
void view_free_model(View* view);
void* view_get_model(View* view);
void view_commit_model(View* view, bool update);

#define with_view_model(view, model, code, update) \
    do {                                           \
        model = view_get_model(view);              \
        { code }                                   \
        view_commit_model(view, update);           \
    } while(0)

/* Internal ViewDispatcher dispatch helpers */
void pp_view_draw(View* view, Canvas* canvas);
bool pp_view_input(View* view, InputEvent* event);
bool pp_view_custom(View* view, uint32_t event);
uint32_t pp_view_previous(View* view);
void pp_view_enter(View* view);
void pp_view_exit(View* view);
