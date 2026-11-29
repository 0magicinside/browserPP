#pragma once
#include <gui/canvas.h>
#include <input/input.h>

#define RECORD_GUI "gui"

typedef enum {
    GuiLayerDesktop = 0,
    GuiLayerWindow = 1,
    GuiLayerFullscreen = 2,
} GuiLayer;

typedef struct Gui Gui;
typedef struct ViewDispatcher ViewDispatcher;

Gui* pp_gui_get_singleton(void);
Canvas* pp_gui_get_canvas(Gui* gui);
void pp_gui_set_view_dispatcher(Gui* gui, ViewDispatcher* vd);
ViewDispatcher* pp_gui_get_view_dispatcher(Gui* gui);
bool pp_gui_render(void);
