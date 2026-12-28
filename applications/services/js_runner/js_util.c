#include "js_runner_i.h"

#define TAG "JsUtil"

void js_log_exception(const char* tag, const char* msg, jerry_value_t exception) {
    FuriString* exception_string = js_get_exception_string(exception);
    FURI_LOG_E(tag, "%s: %s", msg, furi_string_get_cstr(exception_string));
    furi_string_free(exception_string);
}

void js_check_and_free(jerry_value_t val) {
    if(jerry_value_is_exception(val)) {
        js_log_exception(TAG, "check-and-free", val);
    }
    furi_check(!jerry_value_is_exception(val));
    jerry_value_free(val);
}

void js_set_constructor_prototype(jerry_value_t constructor, jerry_value_t prototype) {
    furi_check(jerry_value_is_function(constructor));
    furi_check(jerry_value_is_object(prototype));
    js_set_property(constructor, "prototype", prototype);
}

jerry_value_t js_object_construct(
    const char* name,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    furi_check(name);
    jerry_value_t global_obj = jerry_current_realm();

    jerry_value_t constructor = jerry_object_get_sz(global_obj, name);
    furi_check(jerry_value_is_function(constructor));

    jerry_value_t result = jerry_construct(constructor, args, args_count);

    jerry_value_free(constructor);
    jerry_value_free(global_obj);

    return result;
}

void js_set_property(jerry_value_t object, const char* name, jerry_value_t property) {
    js_check_and_free(jerry_object_set_sz(object, name, property));
    jerry_value_free(property);
}

void js_set_property_sym(
    jerry_value_t object,
    jerry_well_known_symbol_t key,
    jerry_value_t property) {
    jerry_value_t sym = jerry_symbol(key);
    js_check_and_free(jerry_object_set(object, sym, property));
    jerry_value_free(sym);
    jerry_value_free(property);
}

void js_set_method(jerry_value_t object, const char* name, jerry_external_handler_t handler) {
    jerry_value_t fn = jerry_function_external(handler);
    js_check_and_free(jerry_object_set_sz(object, name, fn));
    jerry_value_free(fn);
}

void js_set_method_sym(
    jerry_value_t object,
    jerry_well_known_symbol_t key,
    jerry_external_handler_t handler) {
    jerry_value_t fn = jerry_function_external(handler);
    jerry_value_t sym = jerry_symbol(key);
    js_check_and_free(jerry_object_set(object, sym, fn));
    jerry_value_free(fn);
    jerry_value_free(sym);
}

void js_set_property_getset(
    jerry_value_t object,
    const char* name,
    jerry_external_handler_t getter,
    jerry_external_handler_t setter) {
    furi_check(getter || setter);

    jerry_value_t name_val = jerry_string_sz(name);
    jerry_property_descriptor_t desc = jerry_property_descriptor();

    if(getter) {
        desc.flags |= JERRY_PROP_IS_GET_DEFINED;
        desc.getter = jerry_function_external(getter);
    }
    if(setter) {
        desc.flags |= JERRY_PROP_IS_SET_DEFINED;
        desc.setter = jerry_function_external(setter);
    }
    js_check_and_free(jerry_object_define_own_prop(object, name_val, &desc));
    jerry_value_free(name_val);
    jerry_property_descriptor_free(&desc);
}

jerry_value_t js_iterator_result(bool done, jerry_value_t value) {
    jerry_value_t obj = jerry_object();
    js_check_and_free(jerry_object_set_sz(obj, "value", value));
    jerry_value_t done_val = jerry_boolean(done);
    js_check_and_free(jerry_object_set_sz(obj, "done", done_val));

    jerry_value_free(value);
    jerry_value_free(done_val);
    return obj;
}

char* js_string_to_c_string(jerry_value_t value) {
    if(!jerry_value_is_string(value)) {
        return NULL;
    }

    size_t length = jerry_string_size(value, JERRY_ENCODING_UTF8);
    char* buffer = malloc(length + 1);
    jerry_string_to_buffer(value, JERRY_ENCODING_UTF8, (jerry_char_t*)buffer, length);
    buffer[length] = 0;
    return buffer;
}

char* js_value_to_c_string(jerry_value_t value) {
    jerry_value_t value_string = jerry_value_to_string(value);
    char* buffer = js_string_to_c_string(value_string);
    jerry_value_free(value_string);
    return buffer;
}

FuriString* js_value_to_furi_string(jerry_value_t value) {
    jerry_value_t value_string = jerry_value_to_string(value);
    FuriString* string = js_string_to_furi_string(value_string);
    jerry_value_free(value_string);
    return string;
}

FuriString* js_string_to_furi_string(jerry_value_t value) {
    char* buffer = js_string_to_c_string(value);
    if(!buffer) {
        return NULL;
    }
    FuriString* result = furi_string_alloc_set(buffer);
    free(buffer);
    return result;
}

bool js_string_to_buffer(jerry_value_t value, SizedBuffer* dst) {
    if(!jerry_value_is_string(value)) {
        return false;
    }

    size_t length = jerry_string_size(value, JERRY_ENCODING_UTF8);
    dst->size = length;
    if(length != 0) {
        dst->buffer = malloc(length);
        jerry_string_to_buffer(value, JERRY_ENCODING_UTF8, (jerry_char_t*)dst->buffer, length);
    } else {
        dst->buffer = NULL;
    }
    return true;
}

bool js_exception_is_null(jerry_value_t exception) {
    furi_check(jerry_value_is_exception(exception));
    jerry_value_t val = jerry_exception_value(exception, false);
    const bool is_null = jerry_value_is_null(val);
    jerry_value_free(val);
    return is_null;
}

FuriString* js_get_exception_string(jerry_value_t exception) {
    furi_check(jerry_value_is_exception(exception));
    jerry_value_t val = jerry_exception_value(exception, false);
    jerry_value_t str = jerry_value_to_string(val);
    FuriString* result = js_string_to_furi_string(str);
    furi_check(result);
    jerry_value_free(str);
    jerry_value_free(val);
    return result;
}

void js_copy_property(jerry_value_t dst, jerry_value_t src, const char* key) {
    if(js_object_has_property(src, key)) {
        jerry_value_t val = jerry_object_get_sz(src, key);
        jerry_value_free(jerry_object_set_sz(dst, key, val));
        jerry_value_free(val);
    }
}

bool js_is_instance_of(jerry_value_t obj, const char* constructor_name) {
    jerry_value_t global_obj = jerry_current_realm();
    jerry_value_t constructor = jerry_object_get_sz(global_obj, constructor_name);
    bool result = false;
    if(!jerry_value_is_exception(constructor)) {
        jerry_value_t op_result = jerry_binary_op(JERRY_BIN_OP_INSTANCEOF, obj, constructor);
        result = jerry_value_is_true(op_result);
        jerry_value_free(op_result);
    }
    jerry_value_free(constructor);
    jerry_value_free(global_obj);
    return result;
}

bool js_object_has_property(jerry_value_t object, const char* key) {
    jerry_value_t has = jerry_object_has_sz(object, key);
    bool result = jerry_value_is_true(has);
    jerry_value_free(has);
    return result;
}

jerry_value_t js_object_get_nested_property(
    jerry_value_t object,
    const char* const keys[],
    size_t nesting_count) {
    jerry_value_t current_level = jerry_value_copy(object);
    for(size_t i = 0; i != nesting_count; ++i) {
        if(jerry_value_is_exception(current_level)) {
            return current_level;
        }
        if(js_object_has_property(current_level, keys[i])) {
            jerry_value_t prop = jerry_object_get_sz(current_level, keys[i]);
            jerry_value_free(current_level);
            current_level = prop;
        } else {
            jerry_value_free(current_level);
            return jerry_undefined();
        }
    }
    return current_level;
}

jerry_value_t js_rejected_promise(const char* msg) {
    jerry_value_t ret = jerry_promise();
    jerry_value_t msg_val = jerry_error_sz(JERRY_ERROR_TYPE, msg);
    jerry_value_t is_ok = jerry_promise_reject(ret, msg_val);
    jerry_value_free(is_ok);
    jerry_value_free(msg_val);
    return ret;
}

void js_reject_promise_with_exception(jerry_value_t promise, jerry_value_t exception) {
    jerry_value_t val = jerry_exception_value(exception, true);
    jerry_value_free(jerry_promise_reject(promise, val));
    jerry_value_free(promise);
    jerry_value_free(val);
}

jerry_value_t js_rejected_promise_from_exception(jerry_value_t exception) {
    jerry_value_t val = jerry_exception_value(exception, true);
    jerry_value_t ret = jerry_promise();
    jerry_value_free(jerry_promise_reject(ret, val));
    jerry_value_free(val);
    return ret;
}

jerry_value_t js_utf8_string(const FuriString* s) {
    return jerry_string(
        (const jerry_char_t*)furi_string_get_cstr(s), furi_string_size(s), JERRY_ENCODING_UTF8);
}

bool js_value_to_integer(jerry_value_t value, int* result) {
    jerry_value_t num = jerry_value_to_number(value);
    bool ok = false;
    if(jerry_value_is_number(num)) {
        double d = jerry_value_as_number(num);
        if(isfinite(d) && d < (double)INT_MAX && d > (double)INT_MIN) {
            *result = (int)d;
            ok = true;
        }
    }
    jerry_value_free(num);
    return ok;
}

static void js_runner_array_buffer_heap_destructor(void* data) {
    furi_assert(data);
    free(data);
}

static void js_runner_array_buffer_byte_array_destructor(void* data) {
    furi_assert(data);
    ByteArray_t* byte_array = data;
    ByteArray_clear(*byte_array);
    free(byte_array);
}

jerry_value_t js_arraybuffer_from_byte_array(ByteArray_t* array) {
    const size_t size = ByteArray_size(*array);
    JsRunnerArrayBufferInfo* info = malloc(sizeof(JsRunnerArrayBufferInfo));
    info->data = array;
    info->destructor = js_runner_array_buffer_byte_array_destructor;
    return jerry_arraybuffer_external(ByteArray_get(*array, 0), size, info);
}

jerry_value_t js_arraybuffer_from_sized_buffer(SizedBuffer buffer) {
    JsRunnerArrayBufferInfo* info = malloc(sizeof(JsRunnerArrayBufferInfo));
    info->data = buffer.buffer;
    info->destructor = js_runner_array_buffer_heap_destructor;
    return jerry_arraybuffer_external(buffer.buffer, buffer.size, info);
}

jerry_value_t js_get_iterator(jerry_value_t object) {
    jerry_value_t sym = jerry_symbol(JERRY_SYMBOL_ITERATOR);
    jerry_value_t iterator_fn = jerry_object_get(object, sym);
    jerry_value_free(sym);
    if(jerry_value_is_exception(iterator_fn)) {
        return iterator_fn;
    }
    jerry_value_t iterator = jerry_call(iterator_fn, object, NULL, 0);
    jerry_value_free(iterator_fn);
    return iterator;
}

jerry_value_t js_iterate(jerry_value_t iterable, JsIterateCallback callback, void* context) {
    jerry_value_t iter = js_get_iterator(iterable);
    if(jerry_value_is_exception(iter)) {
        return iter;
    }
    jerry_value_t result = jerry_undefined();
    do {
        jerry_value_t next = jerry_object_get_sz(iter, "next");
        if(jerry_value_is_exception(next)) {
            result = next;
            break;
        }

        bool is_done = false;
        while(!is_done) {
            jerry_value_t next_result = jerry_call(next, iter, NULL, 0);
            if(jerry_value_is_exception(next_result)) {
                result = next_result;
                break;
            }
            do {
                jerry_value_t done = jerry_object_get_sz(next_result, "done");
                if(jerry_value_is_exception(done)) {
                    result = done;
                    is_done = true;
                    break;
                }
                if(jerry_value_to_boolean(done)) {
                    is_done = true;
                } else {
                    jerry_value_t value = jerry_object_get_sz(next_result, "value");
                    if(jerry_value_is_exception(value)) {
                        result = value;
                        is_done = true;
                    } else {
                        jerry_value_t callback_result = callback(value, context);
                        if(jerry_value_is_exception(callback_result)) {
                            result = callback_result;
                            is_done = true;
                            jerry_value_t return_method = jerry_object_get_sz(iter, "return");
                            if(jerry_value_is_function(return_method)) {
                                jerry_value_t return_result =
                                    jerry_call(return_method, iter, NULL, 0);
                                jerry_value_free(return_result);
                            }
                            jerry_value_free(return_method);
                        } else {
                            jerry_value_free(callback_result);
                        }
                        jerry_value_free(value);
                    }
                }
                jerry_value_free(done);
            } while(false);
            jerry_value_free(next_result);
        }
        jerry_value_free(next);
    } while(false);
    jerry_value_free(iter);
    return result;
}
