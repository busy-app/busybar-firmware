#include "audio_file.h"

#include "formats/audio_format.h"

#include <furi.h>

#define TAG "AudioFile"

struct AudioFile {
    File* file;
    const AudioFormat* format;
    void* decoder;
};

AudioFile* audio_file_open(Storage* storage, const char* path) {
    furi_check(storage);
    furi_check(path);

    AudioFile* instance = malloc(sizeof(AudioFile));
    instance->file = storage_file_alloc(storage);

    bool success = false;

    do {
        instance->format = audio_format_find(path);

        if(!instance->format) {
            FURI_LOG_E(TAG, "Unsupported file extension: %s", path);
            break;
        }

        // Waiting for a file being uploaded would deadlock with the thread that is uploading it
        if(!storage_file_open(
               instance->file, path, FSAM_READ, FSOM_OPEN_EXISTING | FSOM_NONBLOCKING)) {
            FURI_LOG_E(
                TAG,
                "Failed to open file: %s (%s)",
                path,
                storage_file_get_error_desc(instance->file));
            break;
        }

        instance->decoder = instance->format->alloc(instance->file);

        if(!instance->format->open(instance->decoder)) {
            FURI_LOG_E(TAG, "Invalid or unsupported file: %s", path);
            break;
        }

        success = true;
    } while(false);

    if(!success) {
        audio_file_close(instance);
        instance = NULL;
    }

    return instance;
}

void audio_file_close(AudioFile* instance) {
    furi_check(instance);

    if(instance->decoder) {
        instance->format->free(instance->decoder);
    }

    storage_file_free(instance->file);
    free(instance);
}

size_t audio_file_read(AudioFile* instance, int16_t* samples, size_t samples_count) {
    furi_check(instance);
    furi_check(samples);

    return instance->format->read(instance->decoder, samples, samples_count);
}
