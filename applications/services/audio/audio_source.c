#include "audio_source.h"

#include <core/check.h>
#include <core/log.h>

#define TAG "AudioSource"

struct AudioSource {
    File* file;
};

AudioSource* audio_source_alloc_file(Storage* storage, const char* path) {
    furi_check(storage);
    furi_check(path);

    AudioSource* instance = malloc(sizeof(AudioSource));
    instance->file = storage_file_alloc(storage);

    // Waiting for a file being uploaded would deadlock with the thread that is uploading it
    if(!storage_file_open(instance->file, path, FSAM_READ, FSOM_OPEN_EXISTING | FSOM_NONBLOCKING)) {
        FURI_LOG_E(
            TAG, "Failed to open file: %s (%s)", path, storage_file_get_error_desc(instance->file));
        audio_source_free(instance);
        instance = NULL;
    }

    return instance;
}

void audio_source_free(AudioSource* instance) {
    furi_check(instance);

    storage_file_free(instance->file);
    free(instance);
}

size_t audio_source_read(AudioSource* instance, void* data, size_t data_size) {
    furi_check(instance);
    furi_check(data);

    return storage_file_read(instance->file, data, data_size);
}

bool audio_source_skip(AudioSource* instance, size_t data_size) {
    furi_check(instance);

    return storage_file_seek(instance->file, data_size, false);
}

bool audio_source_seek(AudioSource* instance, uint32_t offset) {
    furi_check(instance);

    return storage_file_seek(instance->file, offset, true);
}

uint64_t audio_source_get_size(AudioSource* instance) {
    furi_check(instance);

    return storage_file_size(instance->file);
}
