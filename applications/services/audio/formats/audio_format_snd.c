#include "audio_format_i.h"

#include <core/check.h>
#include <core/log.h>

#define TAG "AudioFormatSnd"

typedef struct {
    AudioFormat base;
    AudioSource* source;
} AudioFormatSnd;

static AudioFormat* audio_format_snd_alloc(AudioSource* source) {
    AudioFormatSnd* instance = malloc(sizeof(AudioFormatSnd));
    instance->source = source;
    return &instance->base;
}

static void audio_format_snd_free(AudioFormat* base) {
    furi_assert(base);
    free(base);
}

static bool audio_format_snd_open(AudioFormat* base) {
    furi_assert(base);
    AudioFormatSnd* instance = (AudioFormatSnd*)base;

    uint64_t source_size;
    const bool has_samples = !audio_source_get_size(instance->source, &source_size) ||
                             source_size >= AUDIO_FORMAT_SAMPLE_SIZE;

    if(!has_samples) {
        FURI_LOG_E(TAG, "File is empty");
    }

    return has_samples;
}

static size_t audio_format_snd_read(AudioFormat* base, int16_t* samples, size_t samples_count) {
    furi_assert(base);
    AudioFormatSnd* instance = (AudioFormatSnd*)base;

    const size_t bytes_count = samples_count * AUDIO_FORMAT_SAMPLE_SIZE;
    const size_t bytes_read = audio_source_read(instance->source, samples, bytes_count);

    return bytes_read / AUDIO_FORMAT_SAMPLE_SIZE;
}

const AudioFormatInterface audio_format_snd = {
    .extension = ".snd",
    .alloc = audio_format_snd_alloc,
    .free = audio_format_snd_free,
    .open = audio_format_snd_open,
    .read = audio_format_snd_read,
};
