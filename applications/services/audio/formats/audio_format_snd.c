#include "audio_format_i.h"

#include <furi.h>

#define TAG "AudioFormatSnd"

typedef struct {
    File* file;
} AudioFormatSnd;

static void* audio_format_snd_alloc(File* file) {
    AudioFormatSnd* instance = malloc(sizeof(AudioFormatSnd));
    instance->file = file;

    return instance;
}

static void audio_format_snd_free(void* context) {
    furi_assert(context);
    free(context);
}

static bool audio_format_snd_open(void* context) {
    furi_assert(context);
    AudioFormatSnd* instance = context;

    const bool has_samples = storage_file_size(instance->file) >= sizeof(int16_t);

    if(!has_samples) {
        FURI_LOG_E(TAG, "File is empty");
    }

    return has_samples;
}

static size_t audio_format_snd_read(void* context, int16_t* samples, size_t samples_count) {
    furi_assert(context);
    AudioFormatSnd* instance = context;

    return storage_file_read(instance->file, samples, samples_count * sizeof(int16_t)) /
           sizeof(int16_t);
}

const AudioFormat audio_format_snd = {
    .extension = ".snd",
    .alloc = audio_format_snd_alloc,
    .free = audio_format_snd_free,
    .open = audio_format_snd_open,
    .read = audio_format_snd_read,
};
