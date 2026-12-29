#include "audio_format_i.h"

#include <strings.h>
#include <core/check.h>

extern const AudioFormatInterface audio_format_snd;
extern const AudioFormatInterface audio_format_wav;
extern const AudioFormatInterface audio_format_mp3;

static const AudioFormatInterface* const audio_formats[] = {
    &audio_format_snd,
    &audio_format_wav,
    &audio_format_mp3,
};

static const AudioFormatInterface* audio_format_find_by_ext(const char* ext) {
    const AudioFormatInterface* format = NULL;

    for(size_t i = 0; i < COUNT_OF(audio_formats); ++i) {
        const AudioFormatInterface* candidate_format = audio_formats[i];
        if(strcasecmp(ext, candidate_format->extension) == 0) {
            format = candidate_format;
            break;
        }
    }

    return format;
}

const AudioFormatInterface* audio_format_find(const char* path) {
    furi_check(path);

    const char* file_ext = strrchr(path, '.');

    if(file_ext != NULL) {
        return audio_format_find_by_ext(file_ext);
    }

    return NULL;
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

const AudioFormatInterface*
    audio_format_find_for_stream(const char* content_type, const char* path) {
    furi_check(content_type);
    furi_check(path);

    const AudioFormatInterface* format = NULL;

    for(size_t i = 0; i < COUNT_OF(audio_formats); ++i) {
        if(audio_format_has_content_type(audio_formats[i], content_type)) {
            format = audio_formats[i];
            break;
        }
    }

    if(format == NULL) {
        const AudioFormatInterface* candidate_format = audio_format_find(path);

        if(candidate_format != NULL && candidate_format->content_types != NULL) {
            format = candidate_format;
        }
    }

    return format;
}

void audio_format_mix_to_mono(const int16_t* stereo, int16_t* mono, size_t frames_count) {
    for(size_t i = 0; i < frames_count; ++i) {
        const int32_t left = stereo[i * AudioFormatChannelCountStereo];
        const int32_t right = stereo[i * AudioFormatChannelCountStereo + 1];
        mono[i] = (left + right) / AudioFormatChannelCountStereo;
    }
}
