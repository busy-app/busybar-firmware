#include "sized_buffer.h"

SizedBufferConst sized_buffer_to_const(SizedBuffer buffer) {
    return (SizedBufferConst){
        .buffer = buffer.buffer,
        .size = buffer.size,
    };
}
