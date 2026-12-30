/** @file http_form_data.h
 * @brief HTTP multipart/form-data builder
 */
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

/**
 * Add a string value to a form data.
 *
 * @param[in] instance form data instance
 * @param[in] key data key (form input name, doesn't have to be unique)
 * @param[in] value data value (copied)
 * @param[in] content_type MIME content type (set NULL for default)
 * @return true on success, false if key or content_type contain invalid characters.
 */
bool http_form_data_add_string(
    HttpFormData* instance,
    const char* key,
    SizedBufferConst value,
    const char* content_type);

/**
 * Add a file value to a form data.
 *
 * @param[in] instance form data instance
 * @param[in] key data key (form input name, doesn't have to be unique)
 * @param[in] data data file contents (copied)
 * @param[in] content_type MIME content type (set NULL for default)
 * @param[in] filename file name
 * @return true on success, false if key, content_type, or filename contain invalid characters.
 */
bool http_form_data_add_file(
    HttpFormData* instance,
    const char* key,
    SizedBufferConst data,
    const char* content_type,
    const char* filename);

/**
 * Serialize a form data for HTTP transmission.
 *
 * @param[in] instance form data instance
 * @param[in] boundary unique boundary (RFC 2046)
 * @param[out] dst destination byte array. Must be initialized.
 */
void http_form_data_serialize(const HttpFormData* instance, const char* boundary, ByteArray_t dst);

/**
 * Generate a random boundary for form data serialization.
 *
 * Boundary is a string of 63 characters from the boundary charset (RFC 2046).
 *
 * @return boundary
 */
FuriString* http_form_data_gen_boundary(void);

#ifdef __cplusplus
}
#endif
