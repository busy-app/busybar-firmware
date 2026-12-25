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

SizedBufferConst sized_buffer_to_const(SizedBuffer buffer);
