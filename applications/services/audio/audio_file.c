#include "audio_file.h"

#include <core/check.h>
#include <core/log.h>

#include "formats/audio_format.h"

#define TAG "AudioFile"

struct AudioFile {
    AudioSource* source;
    const AudioFormatInterface* interface;
    AudioFormat* format;
};

AudioFile* audio_file_open(Storage* storage, const char* path) {
    furi_check(storage);
    furi_check(path);

    AudioFile* instance = malloc(sizeof(AudioFile));

    bool success = false;

    do {
        instance->interface = audio_format_find(path);

        if(!instance->interface) {
            FURI_LOG_E(TAG, "Unsupported file extension: %s", path);
            break;
        }

        instance->source = audio_source_alloc_file(storage, path);

        if(!instance->source) {
            break;
        }

        instance->format = instance->interface->alloc(instance->source);

        if(!instance->interface->open(instance->format)) {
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

    if(instance->format) {
        instance->interface->free(instance->format);
    }

    if(instance->source) {
        audio_source_free(instance->source);
    }

    free(instance);
}

size_t audio_file_read(AudioFile* instance, int16_t* samples, size_t samples_count) {
    furi_check(instance);
    furi_check(samples);

    return instance->interface->read(instance->format, samples, samples_count);
}
