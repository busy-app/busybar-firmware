#include "js_display_i.h"

#include <math.h>

jerry_value_t js_display_parse_coordinate(jerry_value_t value, double* out_coordinate) {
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

// Each edge is rounded down on its own, like a point, instead of rounding the origin and the size
// separately: a fractional size, e.g. of a growing shape, then does not lose up to a pixel.
void js_display_snap_rect(const double values[], int32_t out_rect[]) {
    const int32_t left = js_display_snap(values[0], JS_DISPLAY_EDGE_COORDINATE_MAX);
    const int32_t top = js_display_snap(values[1], JS_DISPLAY_EDGE_COORDINATE_MAX);
    const int32_t right = js_display_snap(values[0] + values[2], JS_DISPLAY_EDGE_COORDINATE_MAX);
    const int32_t bottom = js_display_snap(values[1] + values[3], JS_DISPLAY_EDGE_COORDINATE_MAX);

    out_rect[0] = left;
    out_rect[1] = top;
    out_rect[2] = right - left;
    out_rect[3] = bottom - top;
}

jerry_value_t js_display_throw_color_range_error(void) {
    return jerry_throw_sz(JERRY_ERROR_RANGE, "Color must be an integer from 0x000000 to 0xFFFFFF");
}

jerry_value_t js_display_parse_color_hex(jerry_value_t value, uint32_t* out_hex) {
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

jerry_value_t js_display_parse_color(jerry_value_t value, Color* out_color) {
    uint32_t hex = 0;
    const jerry_value_t result = js_display_parse_color_hex(value, &hex);

    if(!jerry_value_is_exception(result)) {
        *out_color = color_hex_to_rgb(hex);
    }

    return result;
}

// Optional, as in the Canvas globalAlpha: from 0 (transparent) to 1 (opaque, the default)
jerry_value_t js_display_parse_opacity(jerry_value_t value, uint8_t* out_opacity) {
    jerry_value_t result = jerry_undefined();

    if(jerry_value_is_undefined(value)) {
        *out_opacity = JS_DISPLAY_OPACITY_OPAQUE;
    } else if(!jerry_value_is_number(value) || !isfinite(jerry_value_as_number(value))) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Opacity must be a finite number");
    } else {
        const double opacity = jerry_value_as_number(value);

        if((opacity < 0) || (opacity > 1)) {
            result = jerry_throw_sz(JERRY_ERROR_RANGE, "Opacity must be from 0 to 1");
        } else {
            *out_opacity = (uint8_t)lround(opacity * JS_DISPLAY_OPACITY_OPAQUE);
        }
    }

    return result;
}
