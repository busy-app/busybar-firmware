#include "http_form_data.h"

#include <furi/furi.h>
#include <toolbox/sized_buffer.h>

#include <m-array.h>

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

typedef struct HttpFormDataEntry {
    FuriString* key;
    HttpFormDataValueType type;
    FuriString* content_type;
    union {
        SizedBuffer string;
        HttpFormDataValueFile file;
    } value;
} HttpFormDataEntry;

static void http_form_data_entry_clear(HttpFormDataEntry* instance);

#define HTTP_FORM_DATA_VALUE_OPLIST \
    M_OPEXTEND(M_POD_OPLIST, CLEAR(API_2(http_form_data_entry_clear)))

ARRAY_DEF(HttpFormDataEntryArray, HttpFormDataEntry, HTTP_FORM_DATA_VALUE_OPLIST);

#define HTTP_FORM_DATA_VALUE_ARRAY_OPLIST \
    ARRAY_OPLIST(HttpFormDataEntryArray, HTTP_FORM_DATA_VALUE_OPLIST)

typedef struct HttpFormData {
    HttpFormDataEntryArray_t values;
} HttpFormData;

static void http_form_data_entry_clear(HttpFormDataEntry* instance) {
    furi_string_free(instance->key);
    furi_string_free(instance->content_type);
    if(instance->type == HttpFormDataValueTypeString) {
        free(instance->value.string.buffer);
    } else if(instance->type == HttpFormDataValueTypeFile) {
        furi_string_free(instance->value.file.filename);
        free(instance->value.file.data.buffer);
    }
}

static void http_form_data_add(HttpFormData* instance, const HttpFormDataEntry* value) {
    HttpFormDataEntryArray_push_back(instance->values, *value);
}

static bool http_form_data_check_parameter(const char* param) {
    return strchr(param, '\r') == NULL && strchr(param, '\n') == NULL &&
           strchr(param, '"') == NULL && strchr(param, '\\') == NULL;
}

static bool http_form_data_check_content_type(const char* param) {
    return strchr(param, '\r') == NULL && strchr(param, '\n') == NULL;
}

HttpFormData* http_form_data_alloc(void) {
    HttpFormData* instance = malloc(sizeof(HttpFormData));
    HttpFormDataEntryArray_init(instance->values);
    return instance;
}

void http_form_data_free(HttpFormData* instance) {
    HttpFormDataEntryArray_clear(instance->values);
    free(instance);
}

bool http_form_data_add_string(
    HttpFormData* instance,
    const char* key,
    SizedBufferConst value,
    const char* content_type) {
    furi_check(instance);
    furi_check(key);

    if(!http_form_data_check_parameter(key)) {
        return false;
    }
    if(content_type && !http_form_data_check_content_type(content_type)) {
        return false;
    }

    HttpFormDataEntry form_data_value = {
        .type = HttpFormDataValueTypeString,
        .key = furi_string_alloc_set(key),
        .content_type = furi_string_alloc_set(
            content_type ? content_type : HTTP_FORM_DATA_DEFAULT_TEXT_CONTENT_TYPE),
        .value.string = sized_buffer_const_copy(value),
    };

    http_form_data_add(instance, &form_data_value);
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

    SizedBuffer own_data = sized_buffer_const_copy(data);

    HttpFormDataEntry form_data_value = {
        .type = HttpFormDataValueTypeFile,
        .key = furi_string_alloc_set(key),
        .content_type = furi_string_alloc_set(
            content_type ? content_type : HTTP_FORM_DATA_DEFAULT_FILE_CONTENT_TYPE),
        .value.file.data = own_data,
        .value.file.filename = furi_string_alloc_set(filename)};

    http_form_data_add(instance, &form_data_value);
    return true;
}

void http_form_data_serialize(const HttpFormData* instance, const char* boundary, ByteArray_t dst) {
    HttpFormDataEntryArray_it_t value_iter;
    HttpFormDataEntryArray_it(value_iter, instance->values);
    while(!HttpFormDataEntryArray_end_p(value_iter)) {
        byte_array_append_c_str(dst, "--");
        byte_array_append_c_str(dst, boundary);
        byte_array_append_c_str(dst, "\r\n");

        const HttpFormDataEntry* entry = HttpFormDataEntryArray_cref(value_iter);
        FuriString* headers = furi_string_alloc_printf(
            "Content-Disposition: form-data; name=\"%s\"", furi_string_get_cstr(entry->key));
        if(entry->type == HttpFormDataValueTypeFile) {
            furi_string_cat_printf(
                headers, "; filename=\"%s\"", furi_string_get_cstr(entry->value.file.filename));
        }
        furi_string_cat_printf(
            headers, "\r\nContent-Type: %s\r\n\r\n", furi_string_get_cstr(entry->content_type));

        byte_array_append_string(dst, headers);
        furi_string_free(headers);

        if(entry->type == HttpFormDataValueTypeString) {
            byte_array_append_buffer(dst, sized_buffer_to_const(entry->value.string));
        } else if(entry->type == HttpFormDataValueTypeFile) {
            byte_array_append_buffer(dst, sized_buffer_to_const(entry->value.file.data));
        }
        byte_array_append_c_str(dst, "\r\n");
        HttpFormDataEntryArray_next(value_iter);
    }
    byte_array_append_c_str(dst, "--");
    byte_array_append_c_str(dst, boundary);
    byte_array_append_c_str(dst, "--");
}

FuriString* http_form_data_gen_boundary(void) {
    static const char boundary_charset[] =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";
    FuriString* result = furi_string_alloc();
    for(size_t i = 0; i != HTTP_FORM_DATA_GENERATED_BOUNDARY_LENGTH; ++i) {
        furi_string_push_back(result, boundary_charset[rand() % (sizeof(boundary_charset) - 1)]);
    }
    return result;
}
