#include "js_display_i.h"

#define JS_DISPLAY_DRAW_COORDINATES_MAX     (4U)
#define JS_DISPLAY_CIRCLE_COORDINATES_COUNT (2U)
// With the center clamped like an edge, the square around the circle then stays within the raster limits
#define JS_DISPLAY_CIRCLE_RADIUS_MAX        (RASTER_COORDINATE_MAX / 4)
#define JS_DISPLAY_CLEAR_COLOR_DEFAULT      (0x000000UL)

typedef struct {
    int32_t coordinates[JS_DISPLAY_DRAW_COORDINATES_MAX];
    int32_t radius; /**< Operations with a radius only. */
    Color color;
} JsDisplayDrawArgs;

typedef void (*JsDisplayDrawHandler)(Raster* raster, const JsDisplayDrawArgs* args);
typedef void (*JsDisplayRoundRectDraw)(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    int32_t radius,
    Color color);
typedef bool (
    *JsDisplayCoverHandler)(const JsDisplaySurfaceObject* object, const int32_t coordinates[]);
typedef void (
    *JsDisplaySnapHandler)(const double values[], size_t values_count, int32_t out_coordinates[]);

typedef enum {
    JsDisplayDrawOpClear,
    JsDisplayDrawOpSetPixel,
    JsDisplayDrawOpFillRect,
    JsDisplayDrawOpStrokeRect,
    JsDisplayDrawOpFillRoundRect,
    JsDisplayDrawOpStrokeRoundRect,
    JsDisplayDrawOpFillCircle,
    JsDisplayDrawOpStrokeCircle,
    JsDisplayDrawOpDrawLine,
    JsDisplayDrawOpMax,
} JsDisplayDrawOp;

typedef struct {
    size_t coordinates_count;
    bool has_radius; /**< A radius follows the coordinates. */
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

static void js_display_rect_snap_handler(
    const double values[],
    size_t values_count,
    int32_t out_coordinates[]) {
    furi_assert(values_count == JS_DISPLAY_RECT_COORDINATES_COUNT);
    UNUSED(values_count);

    js_display_snap_rect(values, out_coordinates);
}

static void js_display_circle_snap_handler(
    const double values[],
    size_t values_count,
    int32_t out_coordinates[]) {
    for(size_t i = 0; i < values_count; ++i) {
        out_coordinates[i] = js_display_snap(values[i], JS_DISPLAY_EDGE_COORDINATE_MAX);
    }
}

// Draw operations

static void js_display_clear_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    raster_fill(raster, args->color);
}

static bool js_display_clear_cover_handler(
    const JsDisplaySurfaceObject* object,
    const int32_t coordinates[]) {
    UNUSED(coordinates);
    const JsDisplayClip* clip = &object->clip;
    return js_display_surface_object_is_covered_by_rect(
        object, clip->left, clip->top, clip->right - clip->left, clip->bottom - clip->top);
}

static void js_display_set_pixel_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    raster_set_pixel(raster, args->coordinates[0], args->coordinates[1], args->color);
}

static void js_display_fill_rect_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    const int32_t* rect = args->coordinates;
    raster_fill_rect(raster, rect[0], rect[1], rect[2], rect[3], args->color);
}

static bool js_display_fill_rect_cover_handler(
    const JsDisplaySurfaceObject* object,
    const int32_t coordinates[]) {
    return js_display_surface_object_is_covered_by_rect(
        object, coordinates[0], coordinates[1], coordinates[2], coordinates[3]);
}

static void js_display_stroke_rect_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    const int32_t* rect = args->coordinates;
    raster_stroke_rect(raster, rect[0], rect[1], rect[2], rect[3], args->color);
}

static void
    js_display_fill_round_rect_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    const int32_t* rect = args->coordinates;
    raster_fill_round_rect(raster, rect[0], rect[1], rect[2], rect[3], args->radius, args->color);
}

static void
    js_display_stroke_round_rect_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    const int32_t* rect = args->coordinates;
    raster_stroke_round_rect(
        raster, rect[0], rect[1], rect[2], rect[3], args->radius, args->color);
}

// A circle is the square around it with corners as large as they can be
static void js_display_circle_draw(
    Raster* raster,
    const JsDisplayDrawArgs* args,
    JsDisplayRoundRectDraw draw) {
    const int32_t radius = MIN(args->radius, JS_DISPLAY_CIRCLE_RADIUS_MAX);
    const int32_t diameter = 2 * radius + 1;
    draw(
        raster,
        args->coordinates[0] - radius,
        args->coordinates[1] - radius,
        diameter,
        diameter,
        radius,
        args->color);
}

static void js_display_fill_circle_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    js_display_circle_draw(raster, args, raster_fill_round_rect);
}

static void js_display_stroke_circle_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    js_display_circle_draw(raster, args, raster_stroke_round_rect);
}

static void js_display_draw_line_draw_handler(Raster* raster, const JsDisplayDrawArgs* args) {
    const int32_t* points = args->coordinates;
    raster_draw_line(raster, points[0], points[1], points[2], points[3], args->color);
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
    [JsDisplayDrawOpFillRoundRect] =
        {
            .coordinates_count = JS_DISPLAY_RECT_COORDINATES_COUNT,
            .has_radius = true,
            .snap = js_display_rect_snap_handler,
            .draw = js_display_fill_round_rect_draw_handler,
        },
    [JsDisplayDrawOpStrokeRoundRect] =
        {
            .coordinates_count = JS_DISPLAY_RECT_COORDINATES_COUNT,
            .has_radius = true,
            .snap = js_display_rect_snap_handler,
            .draw = js_display_stroke_round_rect_draw_handler,
        },
    [JsDisplayDrawOpFillCircle] =
        {
            .coordinates_count = JS_DISPLAY_CIRCLE_COORDINATES_COUNT,
            .has_radius = true,
            .snap = js_display_circle_snap_handler,
            .draw = js_display_fill_circle_draw_handler,
        },
    [JsDisplayDrawOpStrokeCircle] =
        {
            .coordinates_count = JS_DISPLAY_CIRCLE_COORDINATES_COUNT,
            .has_radius = true,
            .snap = js_display_circle_snap_handler,
            .draw = js_display_stroke_circle_draw_handler,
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

static size_t js_display_get_draw_color_index(const JsDisplayDrawOpDescriptor* op) {
    return op->coordinates_count + (op->has_radius ? 1 : 0);
}

// Whole pixels, as the corners are pixel art circles; one too large for the shape is reduced to fit
static jerry_value_t js_display_parse_radius(jerry_value_t value, int32_t* out_radius) {
    double radius = 0;
    jerry_value_t result = js_display_parse_coordinate(value, &radius);

    if(!jerry_value_is_exception(result)) {
        if(radius < 0) {
            result = jerry_throw_sz(JERRY_ERROR_RANGE, "Radius must not be negative");
        } else {
            *out_radius = (int32_t)lround(MIN(radius, JS_DISPLAY_POINT_COORDINATE_MAX));
        }
    }

    return result;
}

static jerry_value_t js_display_parse_draw_color(
    const JsDisplayDrawOpDescriptor* op,
    const jerry_value_t args[],
    jerry_length_t args_count,
    Color* out_color) {
    const size_t color_index = js_display_get_draw_color_index(op);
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
    JsDisplayDrawArgs* out_args,
    uint8_t* out_opacity) {
    const size_t color_index = js_display_get_draw_color_index(op);
    const size_t required_count = color_index + (op->is_color_optional ? 0 : 1);

    jerry_value_t result = jerry_undefined();

    if(args_count < required_count) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Not enough arguments");
    }

    double values[JS_DISPLAY_DRAW_COORDINATES_MAX] = {0};

    for(size_t i = 0; (i < op->coordinates_count) && !jerry_value_is_exception(result); ++i) {
        result = js_display_parse_coordinate(args[i], &values[i]);
    }

    if(!jerry_value_is_exception(result)) {
        op->snap(values, op->coordinates_count, out_args->coordinates);
    }

    if(!jerry_value_is_exception(result) && op->has_radius) {
        result = js_display_parse_radius(args[op->coordinates_count], &out_args->radius);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_draw_color(op, args, args_count, &out_args->color);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_opacity(JS_ARG_OR_UNDEFINED(color_index + 1), out_opacity);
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
    JsDisplayDrawArgs draw_args = {0};
    uint8_t opacity = JS_DISPLAY_OPACITY_OPAQUE;

    jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_draw_args(op, args, args_count, &draw_args, &opacity);
    }

    if(!jerry_value_is_exception(result)) {
        const bool will_overwrite = (op->cover != NULL) &&
                                    op->cover(object, draw_args.coordinates);
        Raster* raster = js_display_surface_object_get_raster(object, will_overwrite, opacity);
        op->draw(raster, &draw_args);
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

jerry_value_t js_display_fill_round_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpFillRoundRect);
}

jerry_value_t js_display_stroke_round_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpStrokeRoundRect);
}

jerry_value_t js_display_fill_circle_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpFillCircle);
}

jerry_value_t js_display_stroke_circle_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpStrokeCircle);
}

jerry_value_t js_display_draw_line_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpDrawLine);
}
