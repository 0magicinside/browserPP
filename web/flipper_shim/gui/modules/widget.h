#pragma once
#include <gui/canvas.h>
#include <gui/modules/widget_elements/widget_element.h>
#include <gui/view.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct Widget Widget;

Widget* widget_alloc(void);
void widget_free(Widget* widget);
View* widget_get_view(Widget* widget);
void widget_reset(Widget* widget);

WidgetElement* widget_add_string_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    Align horizontal,
    Align vertical,
    Font font,
    const char* text);

WidgetElement* widget_add_string_multiline_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    Align horizontal,
    Align vertical,
    Font font,
    const char* text);

WidgetElement* widget_add_text_scroll_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    uint8_t width,
    uint8_t height,
    const char* text);

WidgetElement* widget_add_button_element(
    Widget* widget,
    GuiButtonType button_type,
    const char* text,
    ButtonCallback callback,
    void* context);

WidgetElement* widget_add_icon_element(Widget* widget, uint8_t x, uint8_t y, const Icon* icon);

WidgetElement* widget_add_frame_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    uint8_t width,
    uint8_t height,
    uint8_t radius);

WidgetElement* widget_add_rect_element(
    Widget* widget,
    uint8_t x,
    uint8_t y,
    uint8_t width,
    uint8_t height,
    uint8_t radius,
    bool fill);
