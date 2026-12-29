#include "audio_source_i.h"

#include <core/check.h>

void audio_source_free(AudioSource* instance) {
    furi_check(instance);

    instance->interface->free(instance);
}

size_t audio_source_read(AudioSource* instance, void* data, size_t data_size) {
    furi_check(instance);
    furi_check(data);

    return instance->interface->read(instance, data, data_size);
}

bool audio_source_skip(AudioSource* instance, size_t data_size) {
    furi_check(instance);

    return instance->interface->skip(instance, data_size);
}

bool audio_source_get_size(AudioSource* instance, uint64_t* size) {
    furi_check(instance);
    furi_check(size);

    return instance->interface->get_size(instance, size);
}
