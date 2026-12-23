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
