/**
 * @file byte_array.h
 *
 * @brief Byte array type and methods
 */
#pragma once

#include <furi/core/string.h>
#include <sized_buffer.h>

#include <m-array.h>

#ifdef __cplusplus
extern "C" {
#endif

ARRAY_DEF(ByteArray, uint8_t);

/**
 * @brief Append a FuriString to a ByteArray.
 *
 * @param dst destination byte array.
 * @param src string to append.
 */
void byte_array_append_string(ByteArray_t dst, const FuriString* src);

/**
 * @brief Append data to a ByteArray.
 *
 * @param dst destination byte array.
 * @param src data buffer to append.
 */
void byte_array_append_buffer(ByteArray_t dst, SizedBufferConst src);

/**
 * @brief Append a NULL-terminated string to a ByteArray.
 *
 * @param dst destination byte array.
 * @param src string to append.
 */
void byte_array_append_c_str(ByteArray_t dst, const char* src);

/**
 * @brief Get a pointer to the ByteArray's buffer.
 *
 * @param src byte array.
 * @return SizedBufferConst containing ByteArray's buffer and size.
 */
SizedBufferConst byte_array_get_buffer(const ByteArray_t src);

/**
 * @brief Take ByteArray's data and initialize the ByteArray.
 *
 * @param src byte array. Will be empty after this call.
 * @return SizedBuffer containing old ByteArray's buffer and size. Can be released with free().
 */
SizedBuffer byte_array_into_buffer(ByteArray_t src);

#ifdef __cplusplus
}
#endif
