#include "sized_buffer.h"
#include <stdlib.h>
#include <string.h>

SizedBufferConst sized_buffer_to_const(SizedBuffer buffer) {
    return (SizedBufferConst){
        .buffer = buffer.buffer,
        .size = buffer.size,
    };
}

SizedBuffer sized_buffer_const_copy(SizedBufferConst buffer) {
    if(buffer.size == 0) {
        return (SizedBuffer){0};
    } else {
        SizedBuffer result = {
            .buffer = malloc(buffer.size),
            .size = buffer.size,
        };
        memcpy(result.buffer, buffer.buffer, buffer.size);
        return result;
    }
}
