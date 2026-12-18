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

void audio_format_mix_to_mono(const int16_t* stereo, int16_t* mono, size_t frames_count) {
    for(size_t i = 0; i < frames_count; ++i) {
        const int32_t left = stereo[i * AudioFormatChannelCountStereo];
        const int32_t right = stereo[i * AudioFormatChannelCountStereo + 1];
        mono[i] = (left + right) / AudioFormatChannelCountStereo;
    }
}
