#include "audio_reader.h"
#include "formats/audio_format.h"

#include <core/check.h>
#include <core/log.h>

#define TAG "AudioReader"

struct AudioReader {
    AudioSource* owned_source;
    const AudioFormatInterface* interface;
    AudioFormat* format;
};

AudioReader*
    audio_reader_open_source(AudioSource* source, const char* path, const char* content_type) {
    furi_check(source);
    furi_check(path);

    AudioReader* instance = NULL;

    do {
        const AudioFormatInterface* interface = audio_format_find(path, content_type);

        if(!interface) {
            FURI_LOG_E(
                TAG,
                "Unsupported format: %s, content type '%s'",
                path,
                content_type ? content_type : "");
            break;
        }

        instance = malloc(sizeof(AudioReader));
        instance->interface = interface;
        instance->format = interface->alloc(source);

        if(!interface->open(instance->format)) {
            FURI_LOG_E(TAG, "Invalid or unsupported data: %s", path);
            audio_reader_close(instance);
            instance = NULL;
        }
    } while(false);

    return instance;
}

AudioReader* audio_reader_open_file(Storage* storage, const char* path, AudioError* out_error) {
    furi_check(storage);
    furi_check(path);
    furi_check(out_error);

    AudioReader* instance = NULL;
    AudioError error = AudioErrorNone;

    do {
        AudioSource* source = audio_source_alloc_file(storage, path);

        if(!source) {
            error = AudioErrorFile;
            break;
        }

        instance = audio_reader_open_source(source, path, NULL);

        if(!instance) {
            error = AudioErrorFormat;
            audio_source_free(source);
            break;
        }

        instance->owned_source = source;
    } while(false);

    *out_error = error;

    return instance;
}

void audio_reader_close(AudioReader* instance) {
    furi_check(instance);

    instance->interface->free(instance->format);

    if(instance->owned_source) {
        audio_source_free(instance->owned_source);
    }

    free(instance);
}

size_t audio_reader_read(AudioReader* instance, int16_t* samples, size_t samples_count) {
    furi_check(instance);
    furi_check(samples);

    return instance->interface->read(instance->format, samples, samples_count);
}
