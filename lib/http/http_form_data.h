#pragma once
#include <furi/core/string.h>
#include <toolbox/sized_buffer.h>
#include <toolbox/byte_array.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HttpFormData HttpFormData;

HttpFormData* http_form_data_alloc(void);

void http_form_data_free(HttpFormData* instance);

bool http_form_data_add_string(
    HttpFormData* instance,
    const char* key,
    const char* value,
    const char* content_type);

bool http_form_data_add_file(
    HttpFormData* instance,
    const char* key,
    SizedBufferConst data,
    const char* content_type,
    const char* filename);

void http_form_data_serialize(const HttpFormData* instance, const char* boundary, ByteArray_t dst);

FuriString* http_form_data_gen_boundary(void);

#ifdef __cplusplus
}
#endif
