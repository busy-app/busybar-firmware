#include "js_display_i.h"

#include <math.h>

// Colours read from a plain array per raster write; bounds the stack used by putPixels()
#define JS_DISPLAY_PLAIN_CHUNK_SIZE (64)

typedef enum {
    JsDisplayPutPixelsArgX,
    JsDisplayPutPixelsArgY,
    JsDisplayPutPixelsArgWidth,
    JsDisplayPutPixelsArgHeight,
    JsDisplayPutPixelsArgData,
    JsDisplayPutPixelsArgOpacity,
    JsDisplayPutPixelsArgMax,
} JsDisplayPutPixelsArg;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
    uint8_t opacity;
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

static jerry_value_t js_display_parse_pixel_block(
    const jerry_value_t args[],
    jerry_length_t args_count,
    JsDisplayPixelBlock* out_block) {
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
        result = js_display_parse_opacity(
            JS_ARG_OR_UNDEFINED(JsDisplayPutPixelsArgOpacity), &out_block->opacity);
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
        const bool will_overwrite = js_display_surface_object_is_covered_by_rect(
            object, block->x, block->y, block->width, block->height);
        Raster* raster =
            js_display_surface_object_get_raster(object, will_overwrite, block->opacity);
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
    const JsDisplayPixelBlock* block,
    int32_t column,
    int32_t row,
    size_t colors_count,
    const uint32_t colors[]) {
    const int32_t x = block->x + column;
    const int32_t y = block->y + row;

    jerry_value_t result = jerry_undefined();

    // Reading a plain array can run getters, and they may destroy or present the surface
    if(js_display_surface_object_get_surface(object) == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Surface is destroyed");
    } else if((x <= RASTER_COORDINATE_MAX) && (y <= RASTER_COORDINATE_MAX)) {
        Raster* raster = js_display_surface_object_get_raster(object, false, block->opacity);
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
                result =
                    js_display_put_plain_chunk(object, block, column, row, colors_count, colors);
            }
        }
    }

    return result;
}

jerry_value_t js_display_put_pixels_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    JsDisplaySurfaceObject* object = NULL;
    JsDisplayPixelBlock block = {0};
    JsDisplayPixelData data = {0};
    bool is_data_open = false;

    jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result) && (args_count < JsDisplayPutPixelsArgOpacity)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Not enough arguments");
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_pixel_block(args, args_count, &block);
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
