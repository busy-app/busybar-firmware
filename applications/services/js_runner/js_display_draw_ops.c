#include "js_display_i.h"

#define JS_DISPLAY_DRAW_COORDINATES_MAX   (4U)
#define JS_DISPLAY_RECT_COORDINATES_COUNT (4U)
#define JS_DISPLAY_CLEAR_COLOR_DEFAULT    (0x000000UL)

typedef void (*JsDisplayDrawHandler)(Raster* raster, const int32_t coordinates[], Color color);
typedef bool (*JsDisplayCoverHandler)(const JsDisplaySurface* surface, const int32_t coordinates[]);
typedef void (
    *JsDisplaySnapHandler)(const double values[], size_t values_count, int32_t out_coordinates[]);

typedef enum {
    JsDisplayDrawOpClear,
    JsDisplayDrawOpSetPixel,
    JsDisplayDrawOpFillRect,
    JsDisplayDrawOpStrokeRect,
    JsDisplayDrawOpDrawLine,
    JsDisplayDrawOpMax,
} JsDisplayDrawOp;

typedef struct {
    size_t coordinates_count;
    bool is_color_optional;
    JsDisplaySnapHandler snap; /**< Converts the coordinate arguments to pixels. */
    JsDisplayDrawHandler draw;
    JsDisplayCoverHandler cover; /**< NULL if the operation never overwrites the whole surface. */
} JsDisplayDrawOpDescriptor;

// Coordinate snapping

static void js_display_points_snap_handler(
    const double values[],
    size_t values_count,
    int32_t out_coordinates[]) {
    for(size_t i = 0; i < values_count; ++i) {
        out_coordinates[i] = js_display_snap(values[i], JS_DISPLAY_POINT_COORDINATE_MAX);
    }
}

// Each edge is rounded down on its own, like a point, instead of rounding the origin and the size
// separately: a fractional size, e.g. of a growing shape, then does not lose up to a pixel.
static void js_display_rect_snap_handler(
    const double values[],
    size_t values_count,
    int32_t out_coordinates[]) {
    furi_assert(values_count == JS_DISPLAY_RECT_COORDINATES_COUNT);
    UNUSED(values_count);

    const int32_t left = js_display_snap(values[0], JS_DISPLAY_EDGE_COORDINATE_MAX);
    const int32_t top = js_display_snap(values[1], JS_DISPLAY_EDGE_COORDINATE_MAX);
    const int32_t right = js_display_snap(values[0] + values[2], JS_DISPLAY_EDGE_COORDINATE_MAX);
    const int32_t bottom = js_display_snap(values[1] + values[3], JS_DISPLAY_EDGE_COORDINATE_MAX);

    out_coordinates[0] = left;
    out_coordinates[1] = top;
    out_coordinates[2] = right - left;
    out_coordinates[3] = bottom - top;
}

// Draw operations

static void
    js_display_clear_draw_handler(Raster* raster, const int32_t coordinates[], Color color) {
    UNUSED(coordinates);
    raster_fill(raster, color);
}

static bool
    js_display_clear_cover_handler(const JsDisplaySurface* surface, const int32_t coordinates[]) {
    UNUSED(surface);
    UNUSED(coordinates);
    return true;
}

static void
    js_display_set_pixel_draw_handler(Raster* raster, const int32_t coordinates[], Color color) {
    raster_set_pixel(raster, coordinates[0], coordinates[1], color);
}

static void
    js_display_fill_rect_draw_handler(Raster* raster, const int32_t coordinates[], Color color) {
    raster_fill_rect(
        raster, coordinates[0], coordinates[1], coordinates[2], coordinates[3], color);
}

static bool js_display_fill_rect_cover_handler(
    const JsDisplaySurface* surface,
    const int32_t coordinates[]) {
    return js_display_surface_is_covered_by_rect(
        surface, coordinates[0], coordinates[1], coordinates[2], coordinates[3]);
}

static void
    js_display_stroke_rect_draw_handler(Raster* raster, const int32_t coordinates[], Color color) {
    raster_stroke_rect(
        raster, coordinates[0], coordinates[1], coordinates[2], coordinates[3], color);
}

static void
    js_display_draw_line_draw_handler(Raster* raster, const int32_t coordinates[], Color color) {
    raster_draw_line(
        raster, coordinates[0], coordinates[1], coordinates[2], coordinates[3], color);
}

static const JsDisplayDrawOpDescriptor js_display_draw_ops[] = {
    [JsDisplayDrawOpClear] =
        {
            .coordinates_count = 0,
            .is_color_optional = true,
            .snap = js_display_points_snap_handler,
            .draw = js_display_clear_draw_handler,
            .cover = js_display_clear_cover_handler,
        },
    [JsDisplayDrawOpSetPixel] =
        {
            .coordinates_count = 2,
            .snap = js_display_points_snap_handler,
            .draw = js_display_set_pixel_draw_handler,
        },
    [JsDisplayDrawOpFillRect] =
        {
            .coordinates_count = JS_DISPLAY_RECT_COORDINATES_COUNT,
            .snap = js_display_rect_snap_handler,
            .draw = js_display_fill_rect_draw_handler,
            .cover = js_display_fill_rect_cover_handler,
        },
    [JsDisplayDrawOpStrokeRect] =
        {
            .coordinates_count = JS_DISPLAY_RECT_COORDINATES_COUNT,
            .snap = js_display_rect_snap_handler,
            .draw = js_display_stroke_rect_draw_handler,
        },
    [JsDisplayDrawOpDrawLine] =
        {
            .coordinates_count = 4,
            .snap = js_display_points_snap_handler,
            .draw = js_display_draw_line_draw_handler,
        },
};

static_assert(COUNT_OF(js_display_draw_ops) == JsDisplayDrawOpMax);

// Argument parsing

static jerry_value_t js_display_parse_draw_color(
    const JsDisplayDrawOpDescriptor* op,
    const jerry_value_t args[],
    jerry_length_t args_count,
    Color* out_color) {
    const size_t color_index = op->coordinates_count;
    const bool is_color_given = (color_index < args_count) &&
                                !jerry_value_is_undefined(args[color_index]);

    jerry_value_t result = jerry_undefined();

    if(is_color_given || !op->is_color_optional) {
        result = js_display_parse_color(
            (color_index < args_count) ? args[color_index] : jerry_undefined(), out_color);
    } else {
        *out_color = color_hex_to_rgb(JS_DISPLAY_CLEAR_COLOR_DEFAULT);
    }

    return result;
}

static jerry_value_t js_display_parse_draw_args(
    const JsDisplayDrawOpDescriptor* op,
    const jerry_value_t args[],
    jerry_length_t args_count,
    int32_t out_coordinates[],
    Color* out_color) {
    const size_t required_count = op->coordinates_count + (op->is_color_optional ? 0 : 1);

    jerry_value_t result = jerry_undefined();

    if(args_count < required_count) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Not enough arguments");
    }

    double values[JS_DISPLAY_DRAW_COORDINATES_MAX] = {0};

    for(size_t i = 0; (i < op->coordinates_count) && !jerry_value_is_exception(result); ++i) {
        result = js_display_parse_coordinate(args[i], &values[i]);
    }

    if(!jerry_value_is_exception(result)) {
        op->snap(values, op->coordinates_count, out_coordinates);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_draw_color(op, args, args_count, out_color);
    }

    return result;
}

// Drawing

static jerry_value_t js_display_draw(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    jerry_length_t args_count,
    JsDisplayDrawOp op_id) {
    const JsDisplayDrawOpDescriptor* op = &js_display_draw_ops[op_id];

    JsDisplaySurfaceObject* object = NULL;
    int32_t coordinates[JS_DISPLAY_DRAW_COORDINATES_MAX] = {0};
    Color color = {0};

    jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_draw_args(op, args, args_count, coordinates, &color);
    }

    if(!jerry_value_is_exception(result)) {
        const bool will_overwrite = (op->cover != NULL) && op->cover(object->surface, coordinates);
        Raster* raster = js_display_surface_get_back_raster(object->surface, will_overwrite);
        op->draw(raster, coordinates, color);
    }

    return result;
}

// Surface methods

jerry_value_t js_display_clear_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpClear);
}

jerry_value_t js_display_set_pixel_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpSetPixel);
}

jerry_value_t js_display_fill_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpFillRect);
}

jerry_value_t js_display_stroke_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpStrokeRect);
}

jerry_value_t js_display_draw_line_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpDrawLine);
}
