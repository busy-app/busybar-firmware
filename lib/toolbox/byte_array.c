#include "byte_array.h"

void byte_array_append_string(ByteArray_t dst, const FuriString* src) {
    size_t src_size = furi_string_size(src);
    if(src_size == 0) {
        return;
    }
    size_t old_size = ByteArray_size(dst);
    ByteArray_resize(dst, old_size + src_size);
    memcpy(ByteArray_get(dst, old_size), furi_string_get_cstr(src), src_size);
}

void byte_array_append_buffer(ByteArray_t dst, SizedBufferConst src) {
    if(src.size == 0) {
        return;
    }
    size_t old_size = ByteArray_size(dst);
    ByteArray_resize(dst, old_size + src.size);
    memcpy(ByteArray_get(dst, old_size), src.buffer, src.size);
}

void byte_array_append_c_str(ByteArray_t dst, const char* src) {
    size_t src_size = strlen(src);
    if(src_size == 0) {
        return;
    }
    size_t old_size = ByteArray_size(dst);
    ByteArray_resize(dst, old_size + src_size);
    memcpy(ByteArray_get(dst, old_size), src, src_size);
}
