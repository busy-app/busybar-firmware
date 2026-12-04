#include <furi.h>
#include <furi_hal_random.h>

#include <psa/crypto.h>
#include <mbedtls/platform_time.h>
#include <mbedtls/ssl.h>

#define TAG "mbedtls"

psa_status_t mbedtls_psa_external_get_random(
    mbedtls_psa_external_random_context_t* context,
    uint8_t* output,
    size_t output_size,
    size_t* output_length) {
    UNUSED(context);

    furi_hal_random_fill_buf(output, output_size);
    *output_length = output_size;

    return PSA_SUCCESS;
}

FURI_WEAK void mbedtls_debug_set_threshold(int threshold) {
    UNUSED(threshold);
}

mbedtls_ms_time_t mbedtls_ms_time(void) {
    return (mbedtls_ms_time_t)furi_get_tick() * 1000 / furi_kernel_get_tick_frequency();
}

// The firmware allocator aborts on zero-sized requests.
void* mbedtls_furi_calloc(size_t count, size_t size) {
    void* buffer = NULL;
    if(count && size && count <= SIZE_MAX / size) {
        buffer = calloc(count, size);
    }
    return buffer;
}
