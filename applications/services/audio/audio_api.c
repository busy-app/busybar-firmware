#include "audio_i.h"

static void audio_send_message(Audio* instance, const AudioMessage* message) {
    furi_check(
        furi_message_queue_put(instance->message_queue, message, FuriWaitForever) == FuriStatusOk);

    if(message->lock) {
        api_lock_wait_unlock_and_free(message->lock);
    }
}

AudioPlayResult audio_play_file(Audio* instance, const char* file_name) {
    furi_check(instance);
    furi_check(file_name);

    AudioPlayResult result;

    const AudioMessage msg = {
        .type = AudioMessageTypePlayFile,
        .lock = api_lock_alloc_locked(),
        .play_file =
            {
                .file_name = file_name,
                .out_result = &result,
            },
    };

    audio_send_message(instance, &msg);

    return result;
}

bool audio_stop(Audio* instance) {
    furi_check(instance);

    bool is_playing;

    const AudioMessage msg = {
        .type = AudioMessageTypeStop,
        .lock = api_lock_alloc_locked(),
        .stop =
            {
                .out_is_playing = &is_playing,
            },
    };

    audio_send_message(instance, &msg);

    return is_playing;
}

void audio_set_volume(Audio* instance, float volume) {
    furi_check(instance);
    furi_check(audio_output_is_volume_valid(volume));

    volume = roundf(volume * 100.f) / 100.f;

    atomic_store_explicit(&instance->volume, volume, memory_order_relaxed);

    const AudioMessage msg = {
        .type = AudioMessageTypeUpdateVolume,
    };

    audio_send_message(instance, &msg);
}

float audio_get_volume(Audio* instance) {
    furi_check(instance);

    return atomic_load_explicit(&instance->volume, memory_order_relaxed);
}

FuriPubSub* audio_get_pubsub(Audio* instance) {
    furi_check(instance);
    return instance->event_pubsub;
}
