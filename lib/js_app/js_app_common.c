#include "js_app_common.h"

#include <string.h>
#include <ctype.h>

#define JS_APP_ID_DOT_COUNT_MIN (2u)

static bool js_app_is_valid_id_segment_character(unsigned char character) {
    return islower(character) || isdigit(character) || character == '_' || character == '-';
}

bool js_app_is_valid_id(const char* app_id) {
    size_t length = strnlen(app_id, JS_APP_ID_LEN_MAX + 1);

    unsigned char current_character = *app_id;
    bool is_id_valid = length != 0 && length <= JS_APP_ID_LEN_MAX &&
                       js_app_is_valid_id_segment_character(current_character) &&
                       js_app_is_valid_id_segment_character(app_id[length - 1]);

    size_t dots_count = 0;
    for(size_t i = 1; is_id_valid && i < length - 1; i++) {
        unsigned char previous_character = current_character;

        current_character = app_id[i];
        if(current_character == '.') {
            is_id_valid = previous_character != '.';
            dots_count++;
        } else {
            is_id_valid = js_app_is_valid_id_segment_character(current_character);
        }
    }

    return is_id_valid && dots_count >= JS_APP_ID_DOT_COUNT_MIN;
}
