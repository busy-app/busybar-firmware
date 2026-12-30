#include "byte_array.h"

void byte_array_append_string(ByteArray_t dst, const FuriString* src) {
    size_t src_size = furi_string_size(src);
    if(src_size == 0) {
        return;
    }
    size_t old_size = ByteArray_size(dst);
    ByteArray_safe_get(dst, old_size + src_size - 1);
    memcpy(ByteArray_get(dst, old_size), furi_string_get_cstr(src), src_size);
}

void byte_array_append_buffer(ByteArray_t dst, SizedBufferConst src) {
    if(src.size == 0) {
        return;
    }
    size_t old_size = ByteArray_size(dst);
    ByteArray_safe_get(dst, old_size + src.size - 1);
    memcpy(ByteArray_get(dst, old_size), src.buffer, src.size);
}

void byte_array_append_c_str(ByteArray_t dst, const char* src) {
    size_t src_size = strlen(src);
    if(src_size == 0) {
        return;
    }
    size_t old_size = ByteArray_size(dst);
    ByteArray_safe_get(dst, old_size + src_size - 1);
    memcpy(ByteArray_get(dst, old_size), src, src_size);
}

SizedBufferConst byte_array_get_buffer(const ByteArray_t src) {
    if(ByteArray_size(src) != 0) {
        return (SizedBufferConst){
            .buffer = ByteArray_cget(src, 0),
            .size = ByteArray_size(src),
        };
    } else {
        return (SizedBufferConst){0};
    }
}

#if M_CORE_VERSION_MAJOR != 0 || M_CORE_VERSION_MINOR != 7 || M_CORE_VERSION_PATCHLEVEL != 0
#error "M*LIB version updated: check if implementation of byte_array_to_buffer is sound"
#endif
SizedBuffer byte_array_into_buffer(ByteArray_t src) {
    // M*LIB allocates data with realloc
    const SizedBuffer result = {
        .buffer = src->ptr,
        .size = ByteArray_size(src),
    };
    ByteArray_init(src);
    return result;
}
