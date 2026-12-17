#include "audio_format_i.h"

#include <core/check.h>
#include <core/log.h>

#define TAG "AudioFormatSnd"

typedef struct {
    File* file;
} AudioFormatSnd;

static AudioFormat* audio_format_snd_alloc(File* file) {
    AudioFormatSnd* instance = malloc(sizeof(AudioFormatSnd));
    instance->file = file;
    return instance;
}

static void audio_format_snd_free(void* instance) {
    furi_assert(instance);
    free(instance);
}

static bool audio_format_snd_open(AudioFormat* _instance) {
    furi_assert(_instance);
    AudioFormatSnd* instance = _instance;

    const bool has_samples = storage_file_size(instance->file) >= sizeof(int16_t);

    if(!has_samples) {
        FURI_LOG_E(TAG, "File is empty");
    }

    return has_samples;
}

static size_t
    audio_format_snd_read(AudioFormat* _instance, int16_t* samples, size_t samples_count) {
    furi_assert(_instance);
    AudioFormatSnd* instance = _instance;

    const size_t bytes_count = samples_count * sizeof(int16_t);
    const size_t bytes_read = storage_file_read(instance->file, samples, bytes_count);

    return bytes_read / sizeof(int16_t);
}

const AudioFormatInterface audio_format_snd = {
    .extension = ".snd",
    .alloc = audio_format_snd_alloc,
    .free = audio_format_snd_free,
    .open = audio_format_snd_open,
    .read = audio_format_snd_read,
};
