#include <furi.h>
#include <gui/gui.h>
#include <gui/scene_manager.h>
#include <gui/view.h>
#include <gui/view_dispatcher.h>
#include <dialogs/dialogs.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- View ---------------- */

struct View {
    ViewDrawCallback draw_callback;
    ViewInputCallback input_callback;
    ViewCustomCallback custom_callback;
    ViewPreviousCallback previous_callback;
    ViewCallback enter_callback;
    ViewCallback exit_callback;
    void* context;
    void* model;
    size_t model_size;
    ViewModelType model_type;
};

static bool g_gui_dirty = true;

View* view_alloc(void) {
    return (View*)calloc(1, sizeof(View));
}

void view_free(View* view) {
    if(!view) return;
    free(view->model);
    free(view);
}

void view_set_context(View* view, void* context) {
    if(view) view->context = context;
}

void view_set_draw_callback(View* view, ViewDrawCallback callback) {
    if(view) view->draw_callback = callback;
}

void view_set_input_callback(View* view, ViewInputCallback callback) {
    if(view) view->input_callback = callback;
}

void view_set_custom_callback(View* view, ViewCustomCallback callback) {
    if(view) view->custom_callback = callback;
}

void view_set_previous_callback(View* view, ViewPreviousCallback callback) {
    if(view) view->previous_callback = callback;
}

void view_set_enter_callback(View* view, ViewCallback callback) {
    if(view) view->enter_callback = callback;
}

void view_set_exit_callback(View* view, ViewCallback callback) {
    if(view) view->exit_callback = callback;
}

void view_allocate_model(View* view, ViewModelType type, size_t size) {
    if(!view) return;
    free(view->model);
    view->model = size ? calloc(1, size) : NULL;
    view->model_size = size;
    view->model_type = type;
}

void view_free_model(View* view) {
    if(!view) return;
    free(view->model);
    view->model = NULL;
    view->model_size = 0;
}

void* view_get_model(View* view) {
    return view ? view->model : NULL;
}

void view_commit_model(View* view, bool update) {
    (void)view;
    if(update) g_gui_dirty = true;
}

void pp_view_draw(View* view, Canvas* canvas) {
    if(view && view->draw_callback) {
        view->draw_callback(canvas, view->model);
    }
}

bool pp_view_input(View* view, InputEvent* event) {
    if(view && view->input_callback) {
        return view->input_callback(event, view->context);
    }
    return false;
}

bool pp_view_custom(View* view, uint32_t event) {
    if(view && view->custom_callback) {
        return view->custom_callback(event, view->context);
    }
    return false;
}

uint32_t pp_view_previous(View* view) {
    if(view && view->previous_callback) {
        return view->previous_callback(view->context);
    }
    return VIEW_NONE;
}

void pp_view_enter(View* view) {
    if(view && view->enter_callback) {
        view->enter_callback(view->context);
    }
}

void pp_view_exit(View* view) {
    if(view && view->exit_callback) {
        view->exit_callback(view->context);
    }
}

/* ---------------- ViewDispatcher & Gui ---------------- */

#define MAX_VD_VIEWS 32
#define MAX_EVENT_QUEUE 128

typedef struct {
    uint32_t view_id;
    View* view;
    bool used;
} ViewEntry;

struct ViewDispatcher {
    ViewEntry views[MAX_VD_VIEWS];
    uint32_t current_view_id;
    void* event_context;
    ViewDispatcherCustomEventCallback custom_event_callback;
    ViewDispatcherNavigationEventCallback navigation_event_callback;
    ViewDispatcherTickEventCallback tick_event_callback;
    uint32_t tick_period;
    uint32_t last_tick_event_ms;
    bool queue_enabled;
    bool running;

    uint32_t custom_queue[MAX_EVENT_QUEUE];
    size_t custom_head;
    size_t custom_tail;
};

struct Gui {
    Canvas* canvas;
    ViewDispatcher* view_dispatcher;
};

static Gui g_gui = {0};

Gui* pp_gui_get_singleton(void) {
    if(!g_gui.canvas) g_gui.canvas = pp_canvas_create();
    return &g_gui;
}

void* pp_gui_get_record(void) {
    return pp_gui_get_singleton();
}

Canvas* pp_gui_get_canvas(Gui* gui) {
    if(!gui) gui = pp_gui_get_singleton();
    return gui->canvas;
}

void pp_gui_set_view_dispatcher(Gui* gui, ViewDispatcher* vd) {
    if(!gui) gui = pp_gui_get_singleton();
    gui->view_dispatcher = vd;
}

ViewDispatcher* pp_gui_get_view_dispatcher(Gui* gui) {
    if(!gui) gui = pp_gui_get_singleton();
    return gui->view_dispatcher;
}

static View* vd_find_view(ViewDispatcher* vd, uint32_t view_id) {
    if(!vd || view_id == VIEW_NONE) return NULL;
    for(size_t i = 0; i < MAX_VD_VIEWS; i++) {
        if(vd->views[i].used && vd->views[i].view_id == view_id) {
            return vd->views[i].view;
        }
    }
    return NULL;
}

ViewDispatcher* view_dispatcher_alloc(void) {
    ViewDispatcher* vd = (ViewDispatcher*)calloc(1, sizeof(ViewDispatcher));
    if(vd) {
        vd->current_view_id = VIEW_NONE;
        vd->tick_period = 100;
        vd->running = true;
    }
    return vd;
}

void view_dispatcher_free(ViewDispatcher* vd) {
    if(!vd) return;
    Gui* gui = pp_gui_get_singleton();
    if(gui->view_dispatcher == vd) gui->view_dispatcher = NULL;
    free(vd);
}

void view_dispatcher_enable_queue(ViewDispatcher* vd) {
    if(vd) vd->queue_enabled = true;
}

void view_dispatcher_attach_to_gui(
    ViewDispatcher* vd,
    Gui* gui,
    ViewDispatcherType type) {
    (void)type;
    if(!gui) gui = pp_gui_get_singleton();
    pp_gui_set_view_dispatcher(gui, vd);
}

void view_dispatcher_add_view(ViewDispatcher* vd, uint32_t view_id, View* view) {
    if(!vd || !view) return;
    for(size_t i = 0; i < MAX_VD_VIEWS; i++) {
        if(vd->views[i].used && vd->views[i].view_id == view_id) {
            vd->views[i].view = view;
            return;
        }
    }
    for(size_t i = 0; i < MAX_VD_VIEWS; i++) {
        if(!vd->views[i].used) {
            vd->views[i].used = true;
            vd->views[i].view_id = view_id;
            vd->views[i].view = view;
            return;
        }
    }
}

void view_dispatcher_remove_view(ViewDispatcher* vd, uint32_t view_id) {
    if(!vd) return;
    if(vd->current_view_id == view_id) {
        View* old_v = vd_find_view(vd, view_id);
        pp_view_exit(old_v);
        vd->current_view_id = VIEW_NONE;
    }
    for(size_t i = 0; i < MAX_VD_VIEWS; i++) {
        if(vd->views[i].used && vd->views[i].view_id == view_id) {
            vd->views[i].used = false;
            vd->views[i].view = NULL;
        }
    }
}

void view_dispatcher_switch_to_view(ViewDispatcher* vd, uint32_t view_id) {
    if(!vd) return;
    View* old_v = vd_find_view(vd, vd->current_view_id);
    if(old_v) pp_view_exit(old_v);
    vd->current_view_id = view_id;
    View* new_v = vd_find_view(vd, view_id);
    if(new_v) pp_view_enter(new_v);
    g_gui_dirty = true;
}

void view_dispatcher_set_event_callback_context(ViewDispatcher* vd, void* context) {
    if(vd) vd->event_context = context;
}

void view_dispatcher_set_custom_event_callback(
    ViewDispatcher* vd,
    ViewDispatcherCustomEventCallback callback) {
    if(vd) vd->custom_event_callback = callback;
}

void view_dispatcher_set_navigation_event_callback(
    ViewDispatcher* vd,
    ViewDispatcherNavigationEventCallback callback) {
    if(vd) vd->navigation_event_callback = callback;
}

void view_dispatcher_set_tick_event_callback(
    ViewDispatcher* vd,
    ViewDispatcherTickEventCallback callback,
    uint32_t tick_period) {
    if(vd) {
        vd->tick_event_callback = callback;
        vd->tick_period = tick_period ? tick_period : 1;
    }
}

void view_dispatcher_send_custom_event(ViewDispatcher* vd, uint32_t event) {
    if(!vd) return;
    size_t next = (vd->custom_tail + 1) % MAX_EVENT_QUEUE;
    if(next != vd->custom_head) {
        vd->custom_queue[vd->custom_tail] = event;
        vd->custom_tail = next;
    }
}

void view_dispatcher_run(ViewDispatcher* vd) {
    if(vd) vd->running = true;
    /* Non-blocking in browser port: main loop calls pp_view_dispatcher_process_tick */
}

void view_dispatcher_stop(ViewDispatcher* vd) {
    if(vd) vd->running = false;
}

bool pp_view_dispatcher_is_running(const ViewDispatcher* vd) {
    return vd && vd->running;
}

static void vd_drain_custom_events(ViewDispatcher* vd) {
    int guard = 0;
    while(vd->running && vd->custom_head != vd->custom_tail && guard++ < 128) {
        uint32_t ev = vd->custom_queue[vd->custom_head];
        vd->custom_head = (vd->custom_head + 1) % MAX_EVENT_QUEUE;
        View* v = vd_find_view(vd, vd->current_view_id);
        bool handled = pp_view_custom(v, ev);
        if(!handled && vd->custom_event_callback) {
            vd->custom_event_callback(vd->event_context, ev);
        }
        g_gui_dirty = true;
    }
}

void pp_view_dispatcher_process_tick(ViewDispatcher* vd, uint32_t now_ms) {
    pp_furi_process_timers(now_ms);
    if(!vd || !vd->running) return;
    vd_drain_custom_events(vd);
    if(pp_dialogs_is_active()) {
        pp_dialogs_tick();
        return;
    }
    if(vd->tick_event_callback) {
        if(vd->last_tick_event_ms == 0 ||
           (now_ms - vd->last_tick_event_ms) >= vd->tick_period) {
            vd->last_tick_event_ms = now_ms;
            vd->tick_event_callback(vd->event_context);
            vd_drain_custom_events(vd);
        }
    }
}

void pp_view_dispatcher_push_input(ViewDispatcher* vd, const InputEvent* event) {
    if(!vd || !vd->running || !event) return;
    InputEvent ev = *event;
    if(pp_dialogs_is_active()) {
        pp_dialogs_input(&ev);
        vd_drain_custom_events(vd);
        g_gui_dirty = true;
        return;
    }

    View* v = vd_find_view(vd, vd->current_view_id);
    bool consumed = pp_view_input(v, &ev);
    if(!consumed && ev.key == InputKeyBack && ev.type == InputTypeShort) {
        uint32_t prev = pp_view_previous(v);
        if(prev == VIEW_IGNORE) {
            /* Do nothing */
        } else if(prev == VIEW_NONE) {
            if(vd->navigation_event_callback) {
                vd->navigation_event_callback(vd->event_context);
            }
        } else {
            view_dispatcher_switch_to_view(vd, prev);
        }
    }
    vd_drain_custom_events(vd);
    g_gui_dirty = true;
}

void pp_view_dispatcher_render(ViewDispatcher* vd, Canvas* canvas) {
    if(!canvas) return;
    canvas_clear(canvas);
    if(vd) {
        View* v = vd_find_view(vd, vd->current_view_id);
        if(v) pp_view_draw(v, canvas);
    }
    if(pp_dialogs_is_active()) {
        pp_dialogs_draw(canvas);
    }
}

bool pp_gui_render(void) {
    Gui* gui = pp_gui_get_singleton();
    pp_view_dispatcher_render(gui->view_dispatcher, gui->canvas);
    g_gui_dirty = false;
    return true;
}

/* ---------------- SceneManager ---------------- */

#define MAX_SCENE_STACK 32
#define MAX_SCENES 64

struct SceneManager {
    const SceneManagerHandlers* handlers;
    void* context;
    uint32_t stack[MAX_SCENE_STACK];
    size_t stack_depth;
    uint32_t states[MAX_SCENES];
};

SceneManager* scene_manager_alloc(const SceneManagerHandlers* app_scene_handlers, void* context) {
    SceneManager* sm = (SceneManager*)calloc(1, sizeof(SceneManager));
    if(sm) {
        sm->handlers = app_scene_handlers;
        sm->context = context;
    }
    return sm;
}

void scene_manager_free(SceneManager* sm) {
    free(sm);
}

void scene_manager_set_scene_state(SceneManager* sm, uint32_t scene_id, uint32_t state) {
    if(sm && scene_id < MAX_SCENES) sm->states[scene_id] = state;
}

uint32_t scene_manager_get_scene_state(const SceneManager* sm, uint32_t scene_id) {
    if(sm && scene_id < MAX_SCENES) return sm->states[scene_id];
    return 0;
}

bool scene_manager_handle_custom_event(SceneManager* sm, uint32_t custom_event) {
    if(!sm || sm->stack_depth == 0) return false;
    uint32_t top = sm->stack[sm->stack_depth - 1];
    if(top < sm->handlers->scene_num && sm->handlers->on_event_handlers[top]) {
        SceneManagerEvent ev = {.type = SceneManagerEventTypeCustom, .event = custom_event};
        return sm->handlers->on_event_handlers[top](sm->context, ev);
    }
    return false;
}

bool scene_manager_handle_back_event(SceneManager* sm) {
    if(!sm || sm->stack_depth == 0) return false;
    uint32_t top = sm->stack[sm->stack_depth - 1];
    bool consumed = false;
    if(top < sm->handlers->scene_num && sm->handlers->on_event_handlers[top]) {
        SceneManagerEvent ev = {.type = SceneManagerEventTypeBack, .event = 0};
        consumed = sm->handlers->on_event_handlers[top](sm->context, ev);
    }
    if(!consumed) {
        consumed = scene_manager_previous_scene(sm);
    }
    return consumed;
}

void scene_manager_handle_tick_event(SceneManager* sm) {
    if(!sm || sm->stack_depth == 0) return;
    uint32_t top = sm->stack[sm->stack_depth - 1];
    if(top < sm->handlers->scene_num && sm->handlers->on_event_handlers[top]) {
        SceneManagerEvent ev = {.type = SceneManagerEventTypeTick, .event = 0};
        sm->handlers->on_event_handlers[top](sm->context, ev);
    }
}

void scene_manager_next_scene(SceneManager* sm, uint32_t next_scene_id) {
    if(!sm || next_scene_id >= sm->handlers->scene_num) return;
    if(sm->stack_depth > 0) {
        uint32_t old_top = sm->stack[sm->stack_depth - 1];
        if(old_top < sm->handlers->scene_num && sm->handlers->on_exit_handlers[old_top]) {
            sm->handlers->on_exit_handlers[old_top](sm->context);
        }
    }
    if(sm->stack_depth < MAX_SCENE_STACK) {
        sm->stack[sm->stack_depth++] = next_scene_id;
    } else {
        sm->stack[MAX_SCENE_STACK - 1] = next_scene_id;
    }
    if(sm->handlers->on_enter_handlers[next_scene_id]) {
        sm->handlers->on_enter_handlers[next_scene_id](sm->context);
    }
}

bool scene_manager_previous_scene(SceneManager* sm) {
    if(!sm || sm->stack_depth == 0) return false;
    if(sm->stack_depth == 1) {
        /* Root scene back event: return false so view_dispatcher navigation stops cleanly (or handled) */
        return false;
    }
    uint32_t old_top = sm->stack[sm->stack_depth - 1];
    if(old_top < sm->handlers->scene_num && sm->handlers->on_exit_handlers[old_top]) {
        sm->handlers->on_exit_handlers[old_top](sm->context);
    }
    sm->stack_depth--;
    uint32_t new_top = sm->stack[sm->stack_depth - 1];
    if(new_top < sm->handlers->scene_num && sm->handlers->on_enter_handlers[new_top]) {
        sm->handlers->on_enter_handlers[new_top](sm->context);
    }
    return true;
}

bool scene_manager_has_previous_scene(const SceneManager* sm, uint32_t scene_id) {
    if(!sm || sm->stack_depth < 2) return false;
    for(size_t i = sm->stack_depth - 1; i > 0; i--) {
        if(sm->stack[i - 1] == scene_id) return true;
    }
    return false;
}

bool scene_manager_search_and_switch_to_previous_scene(SceneManager* sm, uint32_t scene_id) {
    return scene_manager_search_and_switch_to_previous_scene_one_of(sm, &scene_id, 1);
}

bool scene_manager_search_and_switch_to_previous_scene_one_of(
    SceneManager* sm,
    const uint32_t* scene_ids,
    size_t scene_ids_size) {
    if(!sm || sm->stack_depth < 2 || !scene_ids) return false;
    for(size_t idx = sm->stack_depth - 1; idx > 0; idx--) {
        uint32_t cand = sm->stack[idx - 1];
        for(size_t j = 0; j < scene_ids_size; j++) {
            if(cand == scene_ids[j]) {
                uint32_t old_top = sm->stack[sm->stack_depth - 1];
                if(old_top < sm->handlers->scene_num && sm->handlers->on_exit_handlers[old_top]) {
                    sm->handlers->on_exit_handlers[old_top](sm->context);
                }
                sm->stack_depth = idx;
                if(cand < sm->handlers->scene_num && sm->handlers->on_enter_handlers[cand]) {
                    sm->handlers->on_enter_handlers[cand](sm->context);
                }
                return true;
            }
        }
    }
    return false;
}

void scene_manager_stop(SceneManager* sm) {
    if(!sm || sm->stack_depth == 0) return;
    uint32_t top = sm->stack[sm->stack_depth - 1];
    if(top < sm->handlers->scene_num && sm->handlers->on_exit_handlers[top]) {
        sm->handlers->on_exit_handlers[top](sm->context);
    }
    sm->stack_depth = 0;
}
