#include "audio_source_file.h"
#include "audio_source_i.h"

#include <core/check.h>
#include <core/log.h>

#define TAG "AudioSourceFile"

typedef struct {
    AudioSource base;
    File* file;
} AudioSourceFile;

static void audio_source_file_free(AudioSource* base) {
    AudioSourceFile* instance = (AudioSourceFile*)base;

    storage_file_free(instance->file);
    free(instance);
}

static size_t audio_source_file_read(AudioSource* base, void* data, size_t data_size) {
    AudioSourceFile* instance = (AudioSourceFile*)base;

    return storage_file_read(instance->file, data, data_size);
}

static bool audio_source_file_skip(AudioSource* base, size_t data_size) {
    AudioSourceFile* instance = (AudioSourceFile*)base;

    return storage_file_seek(instance->file, data_size, false);
}

static bool audio_source_file_get_size(AudioSource* base, uint64_t* size) {
    AudioSourceFile* instance = (AudioSourceFile*)base;

    *size = storage_file_size(instance->file);
    return true;
}

static const AudioSourceInterface audio_source_file_interface = {
    .free = audio_source_file_free,
    .read = audio_source_file_read,
    .skip = audio_source_file_skip,
    .get_size = audio_source_file_get_size,
};

AudioSource* audio_source_file_alloc(Storage* storage, const char* path) {
    furi_check(storage);
    furi_check(path);

    AudioSourceFile* instance = malloc(sizeof(AudioSourceFile));
    instance->base.interface = &audio_source_file_interface;
    instance->file = storage_file_alloc(storage);

    AudioSource* source = &instance->base;

    // Non-blocking: waiting for a file being uploaded would deadlock with the uploading thread
    if(!storage_file_open(instance->file, path, FSAM_READ, FSOM_OPEN_EXISTING | FSOM_NONBLOCKING)) {
        FURI_LOG_E(
            TAG, "Failed to open file: %s (%s)", path, storage_file_get_error_desc(instance->file));
        audio_source_free(source);
        source = NULL;
    }

    return source;
}
