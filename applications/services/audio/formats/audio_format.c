#include "audio_format_i.h"

#include <strings.h>

#include <core/check.h>

extern const AudioFormat audio_format_snd;
extern const AudioFormat audio_format_wav;
extern const AudioFormat audio_format_mp3;

static const AudioFormat* const audio_formats[] = {
    &audio_format_snd,
    &audio_format_wav,
    &audio_format_mp3,
};

const AudioFormat* audio_format_find(const char* path) {
    furi_check(path);

    const AudioFormat* format = NULL;
    const char* extension = strrchr(path, '.');

    for(size_t i = 0; extension && !format && i < COUNT_OF(audio_formats); i++) {
        if(strcasecmp(extension, audio_formats[i]->extension) == 0) {
            format = audio_formats[i];
        }
    }

    return format;
}

void audio_format_mix_to_mono(const int16_t* stereo, int16_t* mono, size_t frames_count) {
    for(size_t i = 0; i < frames_count; i++) {
        const int32_t left = stereo[i * AUDIO_FORMAT_CHANNELS_STEREO];
        const int32_t right = stereo[i * AUDIO_FORMAT_CHANNELS_STEREO + 1];
        mono[i] = (left + right) / AUDIO_FORMAT_CHANNELS_STEREO;
    }
}
