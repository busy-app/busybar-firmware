/**
 * @file sized_buffer.h
 *
 * @brief A common buffer + size structure
 */
#pragma once

#include <stddef.h>

typedef struct SizedBuffer {
    void* buffer;
    size_t size;
} SizedBuffer;

typedef struct SizedBufferConst {
    const void* buffer;
    size_t size;
} SizedBufferConst;

/**
 * @brief Cast a SizedBuffer to a SizedBufferConst.
 *
 * @param[in] src buffer
 * @return const buffer
 */
SizedBufferConst sized_buffer_to_const(SizedBuffer buffer);

/**
 * @brief Allocate a new buffer and copy src's data into it.
 *
 * @param[in] src source buffer
 * @return new buffer with a copy of the data
 */
SizedBuffer sized_buffer_const_copy(SizedBufferConst src);
