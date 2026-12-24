#pragma once

#include <furi/core/string.h>
#include <sized_buffer.h>

#include <m-array.h>

#ifdef __cplusplus
extern "C" {
#endif

ARRAY_DEF(ByteArray, uint8_t);

void byte_array_append_string(ByteArray_t dst, const FuriString* src);

void byte_array_append_buffer(ByteArray_t dst, SizedBufferConst src);

void byte_array_append_c_str(ByteArray_t dst, const char* src);

#ifdef __cplusplus
}
#endif
