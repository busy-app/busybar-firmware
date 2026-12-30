#include "audio_file.h"

#include <core/check.h>
#include <core/log.h>

#define TAG "AudioFile"

struct AudioFile {
    AudioSource* owned_source;
    const AudioFormatInterface* interface;
    AudioFormat* format;
};

AudioFile* audio_file_open_source(AudioSource* source, const AudioFormatInterface* interface) {
    furi_check(source);
    furi_check(interface);

    AudioFile* instance = malloc(sizeof(AudioFile));
    instance->interface = interface;
    instance->format = interface->alloc(source);

    if(!interface->open(instance->format)) {
        audio_file_close(instance);
        instance = NULL;
    }

    return instance;
}

AudioFile* audio_file_open(Storage* storage, const char* path, AudioError* out_error) {
    furi_check(storage);
    furi_check(path);
    furi_check(out_error);

    AudioFile* instance = NULL;
    AudioError error = AudioErrorFormat;

    do {
        const AudioFormatInterface* interface = audio_format_find(path, NULL);

        if(!interface) {
            FURI_LOG_E(TAG, "Unsupported file extension: %s", path);
            break;
        }

        AudioSource* source = audio_source_alloc_file(storage, path);

        if(!source) {
            error = AudioErrorFile;
            break;
        }

        instance = audio_file_open_source(source, interface);

        if(!instance) {
            FURI_LOG_E(TAG, "Invalid or unsupported file: %s", path);
            audio_source_free(source);
            break;
        }

        instance->owned_source = source;
        error = AudioErrorNone;
    } while(false);

    *out_error = error;

    return instance;
}

void audio_file_close(AudioFile* instance) {
    furi_check(instance);

    instance->interface->free(instance->format);

    if(instance->owned_source) {
        audio_source_free(instance->owned_source);
    }

    free(instance);
}

size_t audio_file_read(AudioFile* instance, int16_t* samples, size_t samples_count) {
    furi_check(instance);
    furi_check(samples);

    return instance->interface->read(instance->format, samples, samples_count);
}
