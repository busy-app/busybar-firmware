#pragma once

#include "js_display.h"
#include "js_display_image.h"
#include "js_display_surface.h"

#include <math.h>

#define JS_DISPLAY_COLOR_MAX            (0xFFFFFFUL)
#define JS_DISPLAY_POINT_COORDINATE_MAX ((double)RASTER_COORDINATE_MAX)
// Half of the raster limit, so that the distance between two clamped edges is a valid raster size.
#define JS_DISPLAY_EDGE_COORDINATE_MAX  ((double)(RASTER_COORDINATE_MAX / 2))

struct JsDisplaySurfaceObject {
    JsDisplaySurface* surface; /**< NULL once the surface is destroyed. */
    GuiDisplayId display_id;
    jerry_value_t self; /**< Keeps the JS object alive while the surface is open. */
};

// Arguments (js_display_args.c)

static inline int32_t js_display_snap(double value, double limit) {
    return (int32_t)CLAMP(floor(value), limit, -limit);
}

jerry_value_t js_display_parse_coordinate(jerry_value_t value, double* out_coordinate);
jerry_value_t js_display_throw_color_range_error(void);
jerry_value_t js_display_parse_color_hex(jerry_value_t value, uint32_t* out_hex);
jerry_value_t js_display_parse_color(jerry_value_t value, Color* out_color);

// Surface objects (js_display.c)

JsRunnerApp* js_display_get_app(void);
jerry_value_t
    js_display_get_open_surface(jerry_value_t this_value, JsDisplaySurfaceObject** out_object);

// Draw operations (js_display_draw_ops.c)

jerry_value_t js_display_clear_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_set_pixel_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_fill_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_stroke_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_draw_line_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);

// Pixel blocks (js_display_pixels.c)

jerry_value_t js_display_put_pixels_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);

// Images (js_display_image_api.c)

jerry_value_t js_display_load_image_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_draw_image_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);

// Text (js_display_text.c)

jerry_value_t js_display_measure_text_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_draw_text_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
