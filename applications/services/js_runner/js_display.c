#include "js_display.h"
#include "js_display_surface.h"

#include <math.h>
#include <string.h>

#define JS_DISPLAY_OBJECT_NAME            "display"
#define JS_DISPLAY_DRAW_COORDINATES_MAX   (4U)
#define JS_DISPLAY_RECT_COORDINATES_COUNT (4U)
#define JS_DISPLAY_COLOR_MAX              (0xFFFFFFUL)
#define JS_DISPLAY_CLEAR_COLOR_DEFAULT    (0x000000UL)
#define JS_DISPLAY_POINT_COORDINATE_MAX   ((double)RASTER_COORDINATE_MAX)
// Half of the raster limit, so that the distance between two clamped edges is a valid raster size.
#define JS_DISPLAY_EDGE_COORDINATE_MAX    ((double)(RASTER_COORDINATE_MAX / 2))
// Colours read from a plain array per raster write; bounds the stack used by putPixels()
#define JS_DISPLAY_PLAIN_CHUNK_SIZE       (64)

struct JsDisplaySurfaceObject {
    JsDisplaySurface* surface; /**< NULL once the surface is destroyed. */
    GuiDisplayId display_id;
    jerry_value_t self; /**< Keeps the JS object alive while the surface is open. */
};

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

typedef struct {
    const char* name;
    jerry_external_handler_t handler;
} JsDisplayMethod;

static const char* const js_display_names[] = {
    [GuiDisplayIdFront] = "front",
    [GuiDisplayIdBack] = "back",
};

static_assert(COUNT_OF(js_display_names) == GuiDisplayIdMax);

static void
    js_display_surface_object_free_callback(void* native_p, jerry_object_native_info_t* info_p);

static const jerry_object_native_info_t js_display_surface_native_info = {
    .free_cb = js_display_surface_object_free_callback,
};

// Coordinate snapping

static int32_t js_display_snap(double value, double limit) {
    return (int32_t)CLAMP(floor(value), limit, -limit);
}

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

static jerry_value_t js_display_parse_coordinate(jerry_value_t value, double* out_coordinate) {
    jerry_value_t result = jerry_undefined();

    if(!jerry_value_is_number(value)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Coordinates and sizes must be numbers");
    } else {
        const double number = jerry_value_as_number(value);

        if(!isfinite(number)) {
            result = jerry_throw_sz(JERRY_ERROR_TYPE, "Coordinates and sizes must be finite");
        } else {
            *out_coordinate = number;
        }
    }

    return result;
}

static jerry_value_t js_display_throw_color_range_error(void) {
    return jerry_throw_sz(JERRY_ERROR_RANGE, "Color must be an integer from 0x000000 to 0xFFFFFF");
}

static jerry_value_t js_display_parse_color_hex(jerry_value_t value, uint32_t* out_hex) {
    jerry_value_t result = jerry_undefined();

    if(!jerry_value_is_number(value)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Color must be a number");
    } else {
        const double number = jerry_value_as_number(value);
        const bool is_valid = (number >= 0) && (number <= JS_DISPLAY_COLOR_MAX) &&
                              (floor(number) == number);

        if(!is_valid) {
            result = js_display_throw_color_range_error();
        } else {
            *out_hex = (uint32_t)number;
        }
    }

    return result;
}

static jerry_value_t js_display_parse_color(jerry_value_t value, Color* out_color) {
    uint32_t hex = 0;
    const jerry_value_t result = js_display_parse_color_hex(value, &hex);

    if(!jerry_value_is_exception(result)) {
        *out_color = color_hex_to_rgb(hex);
    }

    return result;
}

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

static bool js_display_parse_display_id(jerry_value_t value, GuiDisplayId* out_display_id) {
    char* name = js_string_to_c_string(value);
    bool is_found = false;

    for(size_t i = 0; (name != NULL) && (i < COUNT_OF(js_display_names)) && !is_found; ++i) {
        if(strcmp(name, js_display_names[i]) == 0) {
            *out_display_id = i;
            is_found = true;
        }
    }

    free(name);
    return is_found;
}

// Surface objects

static JsRunnerApp* js_display_get_app(void) {
    JsRunnerApp* app = js_runner_static_context.app;
    furi_assert(app);
    furi_assert(app->thread == furi_thread_get_current());
    return app;
}

static void
    js_display_surface_object_free_callback(void* native_p, jerry_object_native_info_t* info_p) {
    UNUSED(info_p);

    JsDisplaySurfaceObject* object = native_p;
    furi_assert(object->surface == NULL);
    free(object);
}

static void
    js_display_surface_object_close(JsRunnerAppDisplay* display, JsDisplaySurfaceObject* object) {
    furi_assert(display->surface_objects[object->display_id] == object);

    js_display_surface_free(object->surface);
    object->surface = NULL;
    display->surface_objects[object->display_id] = NULL;

    jerry_value_free(object->self);
}

static jerry_value_t
    js_display_get_open_surface(jerry_value_t this_value, JsDisplaySurfaceObject** out_object) {
    JsDisplaySurfaceObject* object =
        jerry_object_get_native_ptr(this_value, &js_display_surface_native_info);

    jerry_value_t result = jerry_undefined();

    if(object == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Invalid \"this\" value");
    } else if(object->surface == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Surface is destroyed");
    } else {
        *out_object = object;
    }

    return result;
}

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

// Pixel blocks

typedef enum {
    JsDisplayPutPixelsArgX,
    JsDisplayPutPixelsArgY,
    JsDisplayPutPixelsArgWidth,
    JsDisplayPutPixelsArgHeight,
    JsDisplayPutPixelsArgData,
    JsDisplayPutPixelsArgMax,
} JsDisplayPutPixelsArg;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} JsDisplayPixelBlock;

typedef struct {
    jerry_value_t array; /**< The data argument, borrowed. */
    jerry_value_t buffer; /**< ArrayBuffer of a typed array, owned; undefined for a plain array. */
    const uint32_t* colors; /**< Elements of a typed array, NULL for a plain array. */
    jerry_length_t length;
} JsDisplayPixelData;

static jerry_value_t js_display_parse_block_size(jerry_value_t value, int32_t* out_size) {
    double number = 0;
    jerry_value_t result = js_display_parse_coordinate(value, &number);

    if(!jerry_value_is_exception(result)) {
        const bool is_valid = (number >= 1) && (number <= RASTER_COORDINATE_MAX) &&
                              (floor(number) == number);

        if(!is_valid) {
            result =
                jerry_throw_sz(JERRY_ERROR_RANGE, "Width and height must be positive integers");
        } else {
            *out_size = (int32_t)number;
        }
    }

    return result;
}

static jerry_value_t
    js_display_parse_pixel_block(const jerry_value_t args[], JsDisplayPixelBlock* out_block) {
    double x = 0;
    double y = 0;

    jerry_value_t result = js_display_parse_coordinate(args[JsDisplayPutPixelsArgX], &x);

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_coordinate(args[JsDisplayPutPixelsArgY], &y);
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_block_size(args[JsDisplayPutPixelsArgWidth], &out_block->width);
    }
    if(!jerry_value_is_exception(result)) {
        result =
            js_display_parse_block_size(args[JsDisplayPutPixelsArgHeight], &out_block->height);
    }
    if(!jerry_value_is_exception(result)) {
        out_block->x = js_display_snap(x, JS_DISPLAY_POINT_COORDINATE_MAX);
        out_block->y = js_display_snap(y, JS_DISPLAY_POINT_COORDINATE_MAX);
    }

    return result;
}

// Leaves out_data ready for js_display_close_pixel_data(), whatever the result
static jerry_value_t
    js_display_open_pixel_data(jerry_value_t value, JsDisplayPixelData* out_data) {
    out_data->array = value;
    out_data->buffer = jerry_undefined();
    out_data->colors = NULL;
    out_data->length = 0;

    jerry_value_t result = jerry_undefined();

    if(jerry_value_is_array(value)) {
        out_data->length = jerry_array_length(value);
    } else if(
        jerry_value_is_typedarray(value) &&
        (jerry_typedarray_type(value) == JERRY_TYPEDARRAY_UINT32)) {
        jerry_length_t byte_offset = 0;
        out_data->buffer = jerry_typedarray_buffer(value, &byte_offset, NULL);
        const uint8_t* bytes = jerry_arraybuffer_data(out_data->buffer);

        if(bytes == NULL) {
            result = jerry_throw_sz(JERRY_ERROR_TYPE, "Data buffer is not available");
        } else {
            out_data->colors = (const uint32_t*)(bytes + byte_offset);
            out_data->length = jerry_typedarray_length(value);
            furi_assert(((uintptr_t)out_data->colors % sizeof(uint32_t)) == 0);
        }
    } else {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Data must be an Array or a Uint32Array");
    }

    return result;
}

static void js_display_close_pixel_data(JsDisplayPixelData* data) {
    jerry_value_free(data->buffer);
}

static jerry_value_t js_display_put_typed_pixels(
    JsDisplaySurfaceObject* object,
    const JsDisplayPixelBlock* block,
    const JsDisplayPixelData* data) {
    const size_t colors_count = (size_t)block->width * (size_t)block->height;

    bool is_valid = true;
    for(size_t i = 0; (i < colors_count) && is_valid; ++i) {
        is_valid = (data->colors[i] <= JS_DISPLAY_COLOR_MAX);
    }

    jerry_value_t result = jerry_undefined();

    if(!is_valid) {
        result = js_display_throw_color_range_error();
    } else {
        const bool will_overwrite = js_display_surface_is_covered_by_rect(
            object->surface, block->x, block->y, block->width, block->height);
        Raster* raster = js_display_surface_get_back_raster(object->surface, will_overwrite);
        raster_put_pixels(
            raster, block->x, block->y, block->width, block->height, data->colors, block->width);
    }

    return result;
}

static jerry_value_t js_display_read_plain_colors(
    jerry_value_t array,
    uint32_t first_index,
    size_t colors_count,
    uint32_t out_colors[]) {
    jerry_value_t result = jerry_undefined();

    for(size_t i = 0; (i < colors_count) && !jerry_value_is_exception(result); ++i) {
        const jerry_value_t element = jerry_object_get_index(array, first_index + i);

        if(jerry_value_is_exception(element)) {
            result = element;
        } else {
            result = js_display_parse_color_hex(element, &out_colors[i]);
            jerry_value_free(element);
        }
    }

    return result;
}

static jerry_value_t js_display_put_plain_chunk(
    JsDisplaySurfaceObject* object,
    int32_t x,
    int32_t y,
    size_t colors_count,
    const uint32_t colors[]) {
    jerry_value_t result = jerry_undefined();

    // Reading a plain array can run getters, and they may destroy or present the surface
    if(object->surface == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Surface is destroyed");
    } else if((x <= RASTER_COORDINATE_MAX) && (y <= RASTER_COORDINATE_MAX)) {
        Raster* raster = js_display_surface_get_back_raster(object->surface, false);
        raster_put_pixels(raster, x, y, colors_count, 1, colors, colors_count);
    }

    return result;
}

// Draws as it reads, so that a plain array is read only once: an invalid colour stops the drawing
static jerry_value_t js_display_put_plain_pixels(
    JsDisplaySurfaceObject* object,
    const JsDisplayPixelBlock* block,
    const JsDisplayPixelData* data) {
    uint32_t colors[JS_DISPLAY_PLAIN_CHUNK_SIZE];

    jerry_value_t result = jerry_undefined();

    for(int32_t row = 0; (row < block->height) && !jerry_value_is_exception(result); ++row) {
        for(int32_t column = 0; (column < block->width) && !jerry_value_is_exception(result);
            column += JS_DISPLAY_PLAIN_CHUNK_SIZE) {
            const size_t colors_count = MIN(block->width - column, JS_DISPLAY_PLAIN_CHUNK_SIZE);
            const uint32_t first_index = (uint32_t)row * block->width + column;

            result = js_display_read_plain_colors(data->array, first_index, colors_count, colors);

            if(!jerry_value_is_exception(result)) {
                result = js_display_put_plain_chunk(
                    object, block->x + column, block->y + row, colors_count, colors);
            }
        }
    }

    return result;
}

// Surface methods

static jerry_value_t js_display_clear_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpClear);
}

static jerry_value_t js_display_set_pixel_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpSetPixel);
}

static jerry_value_t js_display_fill_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpFillRect);
}

static jerry_value_t js_display_stroke_rect_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpStrokeRect);
}

static jerry_value_t js_display_draw_line_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    return js_display_draw(call_info, args, args_count, JsDisplayDrawOpDrawLine);
}

static jerry_value_t js_display_put_pixels_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    JsDisplaySurfaceObject* object = NULL;
    JsDisplayPixelBlock block = {0};
    JsDisplayPixelData data = {0};
    bool is_data_open = false;

    jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result) && (args_count < JsDisplayPutPixelsArgMax)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Not enough arguments");
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_pixel_block(args, &block);
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_open_pixel_data(args[JsDisplayPutPixelsArgData], &data);
        is_data_open = true;
    }
    if(!jerry_value_is_exception(result) &&
       ((uint64_t)data.length < (uint64_t)block.width * (uint64_t)block.height)) {
        result = jerry_throw_sz(JERRY_ERROR_RANGE, "Data is shorter than width * height");
    }
    if(!jerry_value_is_exception(result)) {
        result = (data.colors != NULL) ? js_display_put_typed_pixels(object, &block, &data) :
                                         js_display_put_plain_pixels(object, &block, &data);
    }

    if(is_data_open) {
        js_display_close_pixel_data(&data);
    }

    return result;
}

static jerry_value_t js_display_present_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);

    JsDisplaySurfaceObject* object = NULL;
    const jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result)) {
        js_display_surface_present(object->surface);
    }

    return result;
}

static jerry_value_t js_display_destroy_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);

    JsDisplaySurfaceObject* object =
        jerry_object_get_native_ptr(call_info->this_value, &js_display_surface_native_info);

    jerry_value_t result = jerry_undefined();

    if(object == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Invalid \"this\" value");
    } else if(object->surface != NULL) {
        JsRunnerApp* app = js_display_get_app();
        js_display_surface_object_close(&app->display, object);
        js_runner_app_stop_if_done(app);
    }

    return result;
}

static const JsDisplayMethod js_display_surface_methods[] = {
    {"clear", js_display_clear_method_handler},
    {"setPixel", js_display_set_pixel_method_handler},
    {"fillRect", js_display_fill_rect_method_handler},
    {"strokeRect", js_display_stroke_rect_method_handler},
    {"drawLine", js_display_draw_line_method_handler},
    {"putPixels", js_display_put_pixels_method_handler},
    {"present", js_display_present_method_handler},
    {"destroy", js_display_destroy_method_handler},
};

static jerry_value_t js_display_surface_object_create(
    JsRunnerAppDisplay* display,
    JsDisplaySurface* surface,
    GuiDisplayId display_id) {
    JsDisplaySurfaceObject* object = malloc(sizeof(JsDisplaySurfaceObject));
    object->surface = surface;
    object->display_id = display_id;

    jerry_value_t js_object = jerry_object();
    jerry_object_set_native_ptr(js_object, &js_display_surface_native_info, object);

    for(size_t i = 0; i < COUNT_OF(js_display_surface_methods); ++i) {
        const JsDisplayMethod* method = &js_display_surface_methods[i];
        js_set_method(js_object, method->name, method->handler);
    }

    js_set_property(js_object, "width", jerry_number(js_display_surface_get_width(surface)));
    js_set_property(js_object, "height", jerry_number(js_display_surface_get_height(surface)));

    object->self = jerry_value_copy(js_object);
    display->surface_objects[display_id] = object;

    return js_object;
}

// Display object

static jerry_value_t js_display_create_surface_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(call_info);

    JsRunnerApp* app = js_display_get_app();
    JsRunnerAppDisplay* display = &app->display;
    GuiDisplayId display_id = GuiDisplayIdMax;

    jerry_value_t result;

    if((args_count < 1) || !js_display_parse_display_id(args[0], &display_id)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Display must be \"front\" or \"back\"");
    } else if(app->should_terminate) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Application is terminating");
    } else if(display->surface_objects[display_id] != NULL) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Surface is already open on this display");
    } else {
        JsDisplaySurface* surface = js_display_surface_alloc(display->gui, display_id);

        if(surface == NULL) {
            result = jerry_throw_sz(JERRY_ERROR_RANGE, "Not enough memory for a surface");
        } else {
            result = js_display_surface_object_create(display, surface, display_id);
        }
    }

    return result;
}

void js_setup_display(void) {
    jerry_value_t global_obj = jerry_current_realm();
    jerry_value_t display_obj = jerry_object();

    js_set_method(display_obj, "createSurface", js_display_create_surface_method_handler);
    js_set_property(global_obj, JS_DISPLAY_OBJECT_NAME, display_obj);

    jerry_value_free(global_obj);
}

void js_runner_app_display_init(JsRunnerAppDisplay* instance) {
    furi_assert(instance);

    memset(instance, 0, sizeof(JsRunnerAppDisplay));
    instance->gui = furi_record_open(RECORD_GUI);
}

void js_runner_app_display_abort(JsRunnerAppDisplay* instance) {
    furi_assert(instance);

    for(size_t i = 0; i < COUNT_OF(instance->surface_objects); ++i) {
        if(instance->surface_objects[i] != NULL) {
            js_display_surface_object_close(instance, instance->surface_objects[i]);
        }
    }
}

void js_runner_app_display_deinit(JsRunnerAppDisplay* instance) {
    furi_assert(instance);

    // The app only stops when idle, which requires every surface to be closed
    furi_check(!js_runner_app_display_has_surfaces(instance));

    furi_record_close(RECORD_GUI);
}

bool js_runner_app_display_has_surfaces(const JsRunnerAppDisplay* instance) {
    furi_assert(instance);

    bool has_surfaces = false;

    for(size_t i = 0; i < COUNT_OF(instance->surface_objects); ++i) {
        has_surfaces = has_surfaces || (instance->surface_objects[i] != NULL);
    }

    return has_surfaces;
}
