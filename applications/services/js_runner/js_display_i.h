#pragma once

#include "js_display.h"
#include "js_display_image.h"
#include "js_display_surface.h"

#include <math.h>

#define JS_DISPLAY_COLOR_MAX              (0xFFFFFFUL)
#define JS_DISPLAY_OPACITY_OPAQUE         (UINT8_MAX)
#define JS_DISPLAY_RECT_COORDINATES_COUNT (4U)
#define JS_DISPLAY_POINT_COORDINATE_MAX   ((double)RASTER_COORDINATE_MAX)
// Half of the raster limit, so that the distance between two clamped edges is a valid raster size.
#define JS_DISPLAY_EDGE_COORDINATE_MAX    ((double)(RASTER_COORDINATE_MAX / 2))

/** A rectangle of a surface: from left and top inclusive to right and bottom exclusive. */
typedef struct {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} JsDisplayClip;

/** The object of a surface, or of a clip of one: both draw on the surface, a clip only inside it. */
struct JsDisplaySurfaceObject {
    JsDisplaySurface* surface; /**< Surface objects only: NULL once the surface is destroyed. */
    GuiDisplayId display_id;
    uint32_t serial; /**< The surface of the display that the object draws on. */
    JsDisplayClip clip; /**< Within the surface; the whole surface for a surface object. */
    bool is_clip;
    bool is_destroyed; /**< Clips only: destroy() was called. */
    jerry_value_t self; /**< Surface objects only: keeps the JS object alive while it is open. */
};

// Arguments (js_display_args.c)

static inline int32_t js_display_snap(double value, double limit) {
    return (int32_t)CLAMP(floor(value), limit, -limit);
}

jerry_value_t js_display_parse_coordinate(jerry_value_t value, double* out_coordinate);
void js_display_snap_rect(const double values[], int32_t out_rect[]);
jerry_value_t js_display_throw_color_range_error(void);
jerry_value_t js_display_parse_color_hex(jerry_value_t value, uint32_t* out_hex);
jerry_value_t js_display_parse_color(jerry_value_t value, Color* out_color);
jerry_value_t js_display_parse_opacity(jerry_value_t value, uint8_t* out_opacity);

// Surface objects (js_display.c)

JsRunnerApp* js_display_get_app(void);
jerry_value_t
    js_display_get_open_surface(jerry_value_t this_value, JsDisplaySurfaceObject** out_object);
JsDisplaySurface* js_display_surface_object_get_surface(const JsDisplaySurfaceObject* object);
Raster* js_display_surface_object_get_raster(
    JsDisplaySurfaceObject* object,
    bool will_overwrite,
    uint8_t opacity);
bool js_display_surface_object_is_covered_by_rect(
    const JsDisplaySurfaceObject* object,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height);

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
jerry_value_t js_display_fill_round_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_stroke_round_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_fill_circle_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);
jerry_value_t js_display_stroke_circle_method_handler(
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
