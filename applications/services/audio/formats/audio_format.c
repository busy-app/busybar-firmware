#include "audio_format.h"

void audio_format_mix_to_mono(const int16_t* stereo, int16_t* mono, size_t frames_count) {
    for(size_t i = 0; i < frames_count; i++) {
        const int32_t left = stereo[i * AUDIO_FORMAT_CHANNELS_STEREO];
        const int32_t right = stereo[i * AUDIO_FORMAT_CHANNELS_STEREO + 1];
        mono[i] = (left + right) / AUDIO_FORMAT_CHANNELS_STEREO;
    }
}
