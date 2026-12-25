#include "http_form_data.h"

#include <furi/furi.h>
#include <toolbox/sized_buffer.h>

#include <m-array.h>
#include <m-dict.h>

#define HTTP_FORM_DATA_DEFAULT_TEXT_CONTENT_TYPE "text/plain"
#define HTTP_FORM_DATA_DEFAULT_FILE_CONTENT_TYPE "application/octet-stream"

#define HTTP_FORM_DATA_GENERATED_BOUNDARY_LENGTH 63

typedef enum HttpFormDataValueType {
    HttpFormDataValueTypeString,
    HttpFormDataValueTypeFile,
} HttpFormDataValueType;

typedef struct HttpFormDataValueFile {
    FuriString* filename;
    SizedBuffer data;
} HttpFormDataValueFile;

typedef struct HttpFormDataValue {
    HttpFormDataValueType type;
    FuriString* content_type;
    union {
        FuriString* string;
        HttpFormDataValueFile file;
    } value;
} HttpFormDataValue;

static void http_form_data_value_init(HttpFormDataValue* instance);
static void http_form_data_value_clear(HttpFormDataValue* instance);

#define HTTP_FORM_DATA_VALUE_OPLIST             \
    M_OPEXTEND(                                 \
        M_POD_OPLIST,                           \
        INIT(API_2(http_form_data_value_init)), \
        CLEAR(API_2(http_form_data_value_clear)))

ARRAY_DEF(HttpFormDataValueArray, HttpFormDataValue, HTTP_FORM_DATA_VALUE_OPLIST);

#define HTTP_FORM_DATA_VALUE_ARRAY_OPLIST \
    ARRAY_OPLIST(HttpFormDataValueArray, HTTP_FORM_DATA_VALUE_OPLIST)

DICT_DEF2(
    HttpFormDataValueDict,
    FuriString*,
    FURI_STRING_OPLIST,
    HttpFormDataValueArray_t,
    HTTP_FORM_DATA_VALUE_ARRAY_OPLIST);

typedef struct HttpFormData {
    HttpFormDataValueDict_t values;
} HttpFormData;

static void http_form_data_value_init(HttpFormDataValue* instance) {
    *instance = (HttpFormDataValue){
        .type = HttpFormDataValueTypeString,
        .content_type = furi_string_alloc(),
        .value.string = furi_string_alloc(),
    };
}

static void http_form_data_value_clear(HttpFormDataValue* instance) {
    furi_string_free(instance->content_type);
    if(instance->type == HttpFormDataValueTypeString) {
        furi_string_free(instance->value.string);
    } else if(instance->type == HttpFormDataValueTypeFile) {
        furi_string_free(instance->value.file.filename);
        free(instance->value.file.data.buffer);
    }
}

static void
    http_form_data_add(HttpFormData* instance, const char* key, const HttpFormDataValue* value) {
    FuriString* own_key = furi_string_alloc_set(key);
    HttpFormDataValueArray_t* values = HttpFormDataValueDict_safe_get(instance->values, own_key);
    furi_string_free(own_key);
    HttpFormDataValueArray_push_back(*values, *value);
}

static bool http_form_data_check_parameter(const char* param) {
    return strchr(param, '\r') == NULL && strchr(param, '\n') == NULL &&
           strchr(param, '"') == NULL;
}

static bool http_form_data_check_content_type(const char* param) {
    return strchr(param, '\r') == NULL && strchr(param, '\n') == NULL;
}

HttpFormData* http_form_data_alloc(void) {
    HttpFormData* instance = malloc(sizeof(HttpFormData));
    HttpFormDataValueDict_init(instance->values);
    return instance;
}

void http_form_data_free(HttpFormData* instance) {
    HttpFormDataValueDict_clear(instance->values);
    free(instance);
}

bool http_form_data_add_string(
    HttpFormData* instance,
    const char* key,
    const char* value,
    const char* content_type) {
    furi_check(instance);
    furi_check(key);
    furi_check(value);

    if(!http_form_data_check_parameter(key)) {
        return false;
    }
    if(content_type && !http_form_data_check_content_type(content_type)) {
        return false;
    }

    HttpFormDataValue form_data_value = {
        .type = HttpFormDataValueTypeString,
        .content_type = furi_string_alloc_set(
            content_type ? content_type : HTTP_FORM_DATA_DEFAULT_TEXT_CONTENT_TYPE),
        .value.string = furi_string_alloc_set(value),
    };

    http_form_data_add(instance, key, &form_data_value);
    return true;
}

bool http_form_data_add_file(
    HttpFormData* instance,
    const char* key,
    SizedBufferConst data,
    const char* content_type,
    const char* filename) {
    furi_check(instance);
    furi_check(key);
    furi_check(filename);

    if(!http_form_data_check_parameter(key)) {
        return false;
    }
    if(!http_form_data_check_parameter(filename)) {
        return false;
    }
    if(content_type && !http_form_data_check_content_type(content_type)) {
        return false;
    }

    SizedBuffer own_data = {
        .size = data.size,
        .buffer = malloc(data.size),
    };
    memcpy(own_data.buffer, data.buffer, data.size);

    HttpFormDataValue form_data_value = {
        .type = HttpFormDataValueTypeFile,
        .content_type = furi_string_alloc_set(
            content_type ? content_type : HTTP_FORM_DATA_DEFAULT_FILE_CONTENT_TYPE),
        .value.file.data = own_data,
        .value.file.filename = furi_string_alloc_set(filename)};

    http_form_data_add(instance, key, &form_data_value);
    return true;
}

void http_form_data_serialize(const HttpFormData* instance, const char* boundary, ByteArray_t dst) {
    HttpFormDataValueDict_it_t key_iter;
    HttpFormDataValueDict_it(key_iter, instance->values);
    while(!HttpFormDataValueDict_end_p(key_iter)) {
        const HttpFormDataValueDict_itref_t* entry = HttpFormDataValueDict_cref(key_iter);
        const FuriString* key = entry->key;

        HttpFormDataValueArray_it_t value_iter;
        HttpFormDataValueArray_it(value_iter, entry->value);
        while(!HttpFormDataValueArray_end_p(value_iter)) {
            byte_array_append_c_str(dst, "--");
            byte_array_append_c_str(dst, boundary);
            byte_array_append_c_str(dst, "\r\n");

            const HttpFormDataValue* value = HttpFormDataValueArray_cref(value_iter);
            FuriString* headers = furi_string_alloc_printf(
                "Content-Disposition: form-data; name=\"%s\"", furi_string_get_cstr(key));
            if(value->type == HttpFormDataValueTypeFile) {
                furi_string_cat_printf(
                    headers,
                    "; filename=\"%s\"",
                    furi_string_get_cstr(value->value.file.filename));
            }
            furi_string_cat_printf(
                headers,
                "\r\nContent-Type: %s\r\n\r\n",
                furi_string_get_cstr(value->content_type));

            byte_array_append_string(dst, headers);
            furi_string_free(headers);

            if(value->type == HttpFormDataValueTypeString) {
                byte_array_append_string(dst, value->value.string);
            } else if(value->type == HttpFormDataValueTypeFile) {
                byte_array_append_buffer(dst, sized_buffer_to_const(value->value.file.data));
            }
            byte_array_append_c_str(dst, "\r\n");
            HttpFormDataValueArray_next(value_iter);
        }

        HttpFormDataValueDict_next(key_iter);
    }
    byte_array_append_c_str(dst, "--");
    byte_array_append_c_str(dst, boundary);
    byte_array_append_c_str(dst, "--");
}

FuriString* http_form_data_gen_boundary(void) {
    static const char boundary_charset[] =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz'()+_-,./:=?";
    FuriString* result = furi_string_alloc();
    for(size_t i = 0; i != HTTP_FORM_DATA_GENERATED_BOUNDARY_LENGTH; ++i) {
        furi_string_push_back(result, boundary_charset[rand() % (sizeof(boundary_charset) - 1)]);
    }
    return result;
}
