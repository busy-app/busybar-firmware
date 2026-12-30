#include "audio_format_i.h"

#include <strings.h>
#include <core/check.h>
#include <core/log.h>

#define TAG "AudioFormat"

extern const AudioFormatInterface audio_format_snd;
extern const AudioFormatInterface audio_format_wav;
extern const AudioFormatInterface audio_format_mp3;

static const AudioFormatInterface* const audio_formats[] = {
    &audio_format_snd,
    &audio_format_wav,
    &audio_format_mp3,
};

static const AudioFormatInterface* audio_format_find_by_extension(const char* path) {
    const AudioFormatInterface* format = NULL;
    const char* extension = strrchr(path, '.');

    if(extension != NULL) {
        for(size_t i = 0; i < COUNT_OF(audio_formats); ++i) {
            if(strcasecmp(extension, audio_formats[i]->extension) == 0) {
                format = audio_formats[i];
                break;
            }
        }
    }

    return format;
}

/* The type may be followed by parameters, e.g. "audio/mpeg; charset=utf-8" */
static bool audio_format_content_type_equal(const char* content_type, const char* expected_type) {
    const size_t type_len = strcspn(content_type, "; \t");

    return type_len == strlen(expected_type) &&
           strncasecmp(content_type, expected_type, type_len) == 0;
}

static bool
    audio_format_has_content_type(const AudioFormatInterface* format, const char* content_type) {
    bool has_content_type = false;

    if(format->content_types != NULL) {
        for(size_t i = 0; format->content_types[i] != NULL; ++i) {
            if(audio_format_content_type_equal(content_type, format->content_types[i])) {
                has_content_type = true;
                break;
            }
        }
    }

    return has_content_type;
}

static const AudioFormatInterface* audio_format_find_by_content_type(const char* content_type) {
    const AudioFormatInterface* format = NULL;

    for(size_t i = 0; i < COUNT_OF(audio_formats); ++i) {
        if(audio_format_has_content_type(audio_formats[i], content_type)) {
            format = audio_formats[i];
            break;
        }
    }

    return format;
}

/* Raw samples cannot be told from any other data, so a wrong response would play as noise */
static const AudioFormatInterface*
    audio_format_reject_unstreamable(const AudioFormatInterface* format, const char* content_type) {
    const bool is_stream = content_type != NULL;
    const bool is_rejected = is_stream && format != NULL && format->content_types == NULL;

    return is_rejected ? NULL : format;
}

const AudioFormatInterface* audio_format_find(const char* path, const char* content_type) {
    furi_check(path);

    const AudioFormatInterface* format = NULL;

    if(content_type != NULL) {
        format = audio_format_find_by_content_type(content_type);
    }

    if(format == NULL) {
        format = audio_format_find_by_extension(path);
    }

    return audio_format_reject_unstreamable(format, content_type);
}

AudioFormat* audio_format_alloc(AudioSource* source, const char* path, const char* content_type) {
    furi_check(source);
    furi_check(path);

    AudioFormat* instance = NULL;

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

        instance = interface->alloc(source);
        instance->interface = interface;

        if(!interface->open(instance)) {
            FURI_LOG_E(TAG, "Invalid or unsupported data: %s", path);
            audio_format_free(instance);
            instance = NULL;
        }
    } while(false);

    return instance;
}

void audio_format_free(AudioFormat* instance) {
    furi_check(instance);

    instance->interface->free(instance);
}

size_t audio_format_read(AudioFormat* instance, int16_t* samples, size_t samples_count) {
    furi_check(instance);
    furi_check(samples);

    return instance->interface->read(instance, samples, samples_count);
}

void audio_format_mix_to_mono(const int16_t* stereo, int16_t* mono, size_t frames_count) {
    for(size_t i = 0; i < frames_count; ++i) {
        const int32_t left = stereo[i * AudioFormatChannelCountStereo];
        const int32_t right = stereo[i * AudioFormatChannelCountStereo + 1];
        mono[i] = (left + right) / AudioFormatChannelCountStereo;
    }
}
