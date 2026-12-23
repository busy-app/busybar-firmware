#include "audio_output_i.h"

static void audio_output_send_message(AudioOutput* instance, AudioOutputMessage* message) {
    message->lock = api_lock_alloc_locked();

    furi_check(
        furi_message_queue_put(instance->message_queue, message, FuriWaitForever) == FuriStatusOk);

    api_lock_wait_unlock_and_free(message->lock);
}

bool audio_output_start(AudioOutput* instance) {
    furi_check(instance);

    bool is_started;

    AudioOutputMessage message = {
        .type = AudioOutputMessageTypeStart,
        .start.out_is_started = &is_started,
    };

    audio_output_send_message(instance, &message);

    return is_started;
}

void audio_output_fade_out(AudioOutput* instance) {
    furi_check(instance);

    AudioOutputMessage message = {.type = AudioOutputMessageTypeFadeOut};
    audio_output_send_message(instance, &message);
}

void audio_output_set_volume(AudioOutput* instance, float volume) {
    furi_check(instance);
    furi_check(audio_output_is_volume_valid(volume));

    atomic_store_explicit(&instance->volume, volume, memory_order_relaxed);
}

bool audio_output_is_volume_valid(float volume) {
    // Every comparison with NaN is false, so NaN is rejected here: keep this form
    return volume >= AUDIO_OUTPUT_VOLUME_MIN && volume <= AUDIO_OUTPUT_VOLUME_MAX;
}
