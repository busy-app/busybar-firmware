#include "js_blob.h"

#include <toolbox/byte_array.h>

#define JS_BLOB_DEFAULT_MIME "application/octet-stream"

typedef struct BlobNative {
    ByteArray_t data;
    FuriString* mime;
} BlobNative;

static void blob_free_cb(void* native_p, jerry_object_native_info_t* info_p);
static const jerry_object_native_info_t blob_native_info = {.free_cb = blob_free_cb};

static jerry_value_t blob_append_arraybuffer(
    struct ByteArray_s* dst,
    jerry_value_t arraybuffer,
    const jerry_size_t* byte_offset,
    const jerry_size_t* byte_length) {
    jerry_size_t size = jerry_arraybuffer_size(arraybuffer);
    uint8_t* data = jerry_arraybuffer_data(arraybuffer);
    if(data == NULL) {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "Out of memory");
    }
    if(byte_offset) {
        data += *byte_offset;
    }
    if(byte_length) {
        size = *byte_length;
    }
    SizedBufferConst buffer = {
        .size = size,
        .buffer = data,
    };
    byte_array_append_buffer(dst, buffer);
    return jerry_undefined();
}

static jerry_value_t blob_each_part_callback(jerry_value_t part, void* context) {
    struct ByteArray_s* dst = context;

    if(jerry_value_is_arraybuffer(part) || jerry_value_is_shared_arraybuffer(part)) {
        return blob_append_arraybuffer(dst, part, NULL, NULL);
    } else if(jerry_value_is_typedarray(part)) {
        jerry_size_t byte_offset = 0;
        jerry_size_t byte_length = 0;
        jerry_value_t arraybuffer = jerry_typedarray_buffer(part, &byte_offset, &byte_length);
        furi_check(
            jerry_value_is_arraybuffer(arraybuffer) ||
            jerry_value_is_shared_arraybuffer(arraybuffer));
        jerry_value_t result =
            blob_append_arraybuffer(dst, arraybuffer, &byte_offset, &byte_length);
        jerry_value_free(arraybuffer);
        return result;
    } else if(jerry_value_is_dataview(part)) {
        jerry_size_t byte_offset = 0;
        jerry_size_t byte_length = 0;
        jerry_value_t arraybuffer = jerry_dataview_buffer(part, &byte_offset, &byte_length);
        if(jerry_value_is_exception(arraybuffer)) {
            return arraybuffer;
        }
        furi_check(
            jerry_value_is_arraybuffer(arraybuffer) ||
            jerry_value_is_shared_arraybuffer(arraybuffer));
        jerry_value_t result =
            blob_append_arraybuffer(dst, arraybuffer, &byte_offset, &byte_length);
        jerry_value_free(arraybuffer);
        return result;
    } else if(jerry_value_is_string(part)) {
        SizedBuffer buffer = {0};
        js_string_to_buffer(part, &buffer);
        byte_array_append_buffer(dst, sized_buffer_to_const(buffer));
        if(buffer.buffer) {
            free(buffer.buffer);
        }
    } else if(js_is_instance_of(part, JS_BLOB_CLASS_NAME)) {
        SizedBufferConst buffer = js_blob_get_buffer(part);
        byte_array_append_buffer(dst, buffer);
    } else {
        jerry_value_t string_value = jerry_value_to_string(part);
        if(jerry_value_is_exception(string_value)) {
            return string_value;
        }
        SizedBuffer buffer = {0};
        js_string_to_buffer(string_value, &buffer);
        jerry_value_free(string_value);
        byte_array_append_buffer(dst, sized_buffer_to_const(buffer));
        if(buffer.buffer) {
            free(buffer.buffer);
        }
    }
    return jerry_undefined();
}

static jerry_value_t blob_parse_parts(ByteArray_t dst, jerry_value_t parts_arg) {
    ByteArray_init(dst);
    if(jerry_value_is_undefined(parts_arg)) {
        return jerry_undefined();
    }
    jerry_value_t result = js_iterate(parts_arg, blob_each_part_callback, dst);
    if(jerry_value_is_exception(result)) {
        ByteArray_clear(dst);
    }
    return result;
}

static FuriString* blob_parse_mime(jerry_value_t options_arg) {
    FuriString* result = NULL;
    if(js_object_has_property(options_arg, "type")) {
        jerry_value_t type = jerry_object_get_sz(options_arg, "type");
        if(!jerry_value_is_undefined(type)) {
            result = js_value_to_furi_string(type);
        }
        jerry_value_free(type);
    }
    if(result == NULL) {
        result = furi_string_alloc_set(JS_BLOB_DEFAULT_MIME);
    }
    return result;
}

static jerry_value_t blob_constructor(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);
    JS_CHECK_CONSTRUCTOR();

    jerry_value_t parts_arg = JS_ARG_OR_UNDEFINED(0);
    jerry_value_t options_arg = JS_ARG_OR_UNDEFINED(1);

    ByteArray_t data;
    jerry_value_t parts_result = blob_parse_parts(data, parts_arg);
    if(jerry_value_is_exception(parts_result)) {
        return parts_result;
    }

    BlobNative* instance = malloc(sizeof(BlobNative));
    ByteArray_init_move(instance->data, data);
    instance->mime = blob_parse_mime(options_arg);

    jerry_object_set_native_ptr(call_info->this_value, &blob_native_info, instance);

    return jerry_undefined();
}

static void blob_free_cb(void* native_p, jerry_object_native_info_t* info_p) {
    UNUSED(info_p);
    BlobNative* instance = native_p;
    ByteArray_clear(instance->data);
    furi_string_free(instance->mime);
    free(instance);
}

SizedBufferConst js_blob_get_buffer(jerry_value_t blob) {
    BlobNative* instance = jerry_object_get_native_ptr(blob, &blob_native_info);
    furi_check(instance);
    return byte_array_get_buffer(instance->data);
}

const FuriString* js_blob_get_mime(jerry_value_t blob) {
    BlobNative* instance = jerry_object_get_native_ptr(blob, &blob_native_info);
    furi_check(instance);
    return instance->mime;
}

void js_setup_blob(void) {
    jerry_value_t global_obj = jerry_current_realm();

    jerry_value_t constructor = jerry_function_external(blob_constructor);
    jerry_value_free(jerry_object_set_sz(global_obj, JS_BLOB_CLASS_NAME, constructor));

    jerry_value_t prototype = jerry_object();

    js_set_constructor_prototype(constructor, prototype);

    jerry_value_free(constructor);
    jerry_value_free(global_obj);
}
