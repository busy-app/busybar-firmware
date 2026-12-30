#include "js_form_data.h"
#include "js_blob.h"

#include <http/http_form_data.h>

#define FORM_DATA_TEXT_MIME        "text/plain"
#define FORM_DATA_DEFAULT_FILENAME "blob"

typedef struct FormDataNative {
    HttpFormData* form_data;
} FormDataNative;

static void form_data_free_cb(void* native_p, jerry_object_native_info_t* info_p);

static const jerry_object_native_info_t form_data_native_info = {.free_cb = form_data_free_cb};

static jerry_value_t
    form_data_set_string(FormDataNative* instance, const char* key, jerry_value_t value_arg) {
    jerry_value_t value_str = jerry_value_to_string(value_arg);
    if(jerry_value_is_exception(value_str)) {
        return value_str;
    }
    SizedBuffer value;
    js_string_to_buffer(value_str, &value);
    jerry_value_t result;
    if(http_form_data_add_string(
           instance->form_data, key, sized_buffer_to_const(value), FORM_DATA_TEXT_MIME)) {
        result = jerry_undefined();
    } else {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Invalid parameter");
    }
    free(value.buffer);
    jerry_value_free(value_str);
    return result;
}

static jerry_value_t form_data_set_blob(
    FormDataNative* instance,
    const char* key,
    jerry_value_t arg_value,
    jerry_value_t arg_filename) {
    SizedBufferConst data = js_blob_get_buffer(arg_value);
    const FuriString* blob_mime = js_blob_get_mime(arg_value);

    char* filename = NULL;
    if(!jerry_value_is_undefined(arg_filename)) {
        jerry_value_t filename_str = jerry_value_to_string(arg_filename);
        if(jerry_value_is_exception(filename_str)) {
            return filename_str;
        }
        filename = js_string_to_c_string(filename_str);
        jerry_value_free(filename_str);
    }

    jerry_value_t result = jerry_undefined();
    if(!http_form_data_add_file(
           instance->form_data,
           key,
           data,
           furi_string_get_cstr(blob_mime),
           filename ? filename : FORM_DATA_DEFAULT_FILENAME)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Invalid parameter");
    }
    if(filename) {
        free(filename);
    }
    return result;
}

static jerry_value_t form_data_append(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    FormDataNative* instance =
        jerry_object_get_native_ptr(call_info->this_value, &form_data_native_info);
    JS_CHECK_INSTANCE();
    JS_CHECK_ARGS_COUNT(2);

    jerry_value_t str_key = jerry_value_to_string(JS_ARG(0));
    if(jerry_value_is_exception(str_key)) {
        return str_key;
    }

    char* key = js_value_to_c_string(str_key);
    furi_check(key);

    jerry_value_t result;

    jerry_value_t arg_value = JS_ARG_OR_UNDEFINED(1);
    if(js_is_instance_of(arg_value, JS_BLOB_CLASS_NAME)) {
        jerry_value_t arg_filename = JS_ARG_OR_UNDEFINED(2);
        result = form_data_set_blob(instance, key, arg_value, arg_filename);
    } else {
        result = form_data_set_string(instance, key, arg_value);
    }

    free(key);
    jerry_value_free(str_key);

    return result;
}

static jerry_value_t form_data_constructor(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);
    JS_CHECK_CONSTRUCTOR();

    FormDataNative* instance = malloc(sizeof(FormDataNative));
    instance->form_data = http_form_data_alloc();

    jerry_object_set_native_ptr(call_info->this_value, &form_data_native_info, instance);

    return jerry_undefined();
}

HttpFormData* js_form_data_get_inner(jerry_value_t form_data) {
    FormDataNative* instance = jerry_object_get_native_ptr(form_data, &form_data_native_info);
    furi_check(instance);
    return instance->form_data;
}

void js_setup_form_data(void) {
    jerry_value_t global_obj = jerry_current_realm();

    jerry_value_t constructor = jerry_function_external(form_data_constructor);
    jerry_value_free(jerry_object_set_sz(global_obj, JS_FORM_DATA_CLASS_NAME, constructor));

    jerry_value_t prototype = jerry_object();
    js_set_method(prototype, "append", form_data_append);

    js_set_constructor_prototype(constructor, prototype);

    jerry_value_free(constructor);
    jerry_value_free(global_obj);
}

static void form_data_free_cb(void* native_p, jerry_object_native_info_t* info_p) {
    UNUSED(info_p);
    FormDataNative* instance = native_p;
    http_form_data_free(instance->form_data);
    free(instance);
}
