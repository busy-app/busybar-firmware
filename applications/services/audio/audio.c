#include "audio_i.h"

#include <json_helper.h>

typedef void (*AudioApiMessageHandler)(Audio* instance, AudioMessage* api_message);

static void audio_on_output_finished_callback(void* context) {
    furi_assert(context);
    Audio* instance = context;
    furi_event_loop_set_custom_event(instance->event_loop, AudioCustomEventOutputFinished);
}

static void audio_on_decoder_ready_callback(void* context) {
    furi_assert(context);
    audio_playback_start_output(context);
}

static void audio_on_amplifier_ready_callback(void* context) {
    furi_assert(context);
    Audio* instance = context;

    AUDIO_TRACE("Amplifier warmup done");
    audio_playback_start_queued(instance);
}

static void audio_stream_start_timer_callback(void* context) {
    furi_assert(context);
    audio_playback_handle_stream_start_timeout(context);
}

static void audio_play_file_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessagePlayFile* message = &api_message->play_file;
    furi_assert(message->out_result);

    *message->out_result = audio_playback_play_file(instance, message->file_name, false);
}

static void
    audio_play_notification_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessagePlayFile* message = &api_message->play_notification;
    furi_assert(message->out_result);

    if(audio_playback_can_play_notification(instance)) {
        *message->out_result = audio_playback_play_file(instance, message->file_name, true);
    } else {
        *message->out_result = (AudioPlayResult){.error = AudioErrorBusy};
    }
}

static void audio_play_url_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessagePlayUrl* message = &api_message->play_url;
    furi_assert(message->out_result);

    *message->out_result = audio_playback_play_url(instance, message->url);
}

static void audio_stop_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessageStop* message = &api_message->stop;
    furi_assert(message->out_is_playing);

    *message->out_is_playing = audio_playback_stop(instance);
}

static void audio_update_volume_api_message_handler(Audio* instance, AudioMessage* api_message) {
    UNUSED(api_message);

    // Every caller stores the volume before sending: the last message sees the last value
    const float volume = atomic_load_explicit(&instance->volume, memory_order_relaxed);

    audio_output_set_volume(instance->output, volume);
    json_config_write_single_number(AUDIO_CONFIG_FILE, "volume", volume);

    AudioEvent pub_event = {.type = AudioEventTypeVolumeUpdate};
    furi_pubsub_publish(instance->event_pubsub, &pub_event);
}

static const AudioApiMessageHandler audio_api_message_handlers[] = {
    [AudioMessageTypePlayFile] = audio_play_file_api_message_handler,
    [AudioMessageTypePlayNotification] = audio_play_notification_api_message_handler,
    [AudioMessageTypePlayUrl] = audio_play_url_api_message_handler,
    [AudioMessageTypeStop] = audio_stop_api_message_handler,
    [AudioMessageTypeUpdateVolume] = audio_update_volume_api_message_handler,
};

static_assert(COUNT_OF(audio_api_message_handlers) == AudioMessageTypeMax);

static void audio_message_queue_callback(FuriEventLoopObject* object, void* context) {
    furi_assert(context);
    Audio* instance = context;
    furi_assert(object == instance->message_queue);

    AudioMessage api_message;
    while(furi_message_queue_get(instance->message_queue, &api_message, 0) == FuriStatusOk) {
        const AudioMessageType type = api_message.type;
        furi_check(type < AudioMessageTypeMax);

        audio_api_message_handlers[type](instance, &api_message);

        if(api_message.lock != NULL) {
            api_lock_unlock(api_message.lock);
        }
    }
}

static void audio_custom_event_callback(uint32_t events, void* context) {
    furi_assert(context);
    Audio* instance = context;

    /* The event loop may re-arm its notify flag after the event bits were already drained */
    if(events & AudioCustomEventOutputFinished) {
        audio_playback_handle_output_finished(instance);
    }

    if(events & AudioCustomEventStreamReady) {
        audio_playback_handle_stream_ready(instance);
    }

    if(events & AudioCustomEventStreamStateChanged) {
        audio_playback_update_status(instance);
    }

    if(events & AudioCustomEventStreamFinished) {
        audio_playback_handle_stream_finished(instance);
    }
}

static void audio_load_settings(Audio* instance) {
    float default_volume = AUDIO_VOLUME_DEFAULT;
    float volume = AUDIO_VOLUME_DEFAULT;
    json_config_read_single_number(AUDIO_CONFIG_FILE, "volume", &volume, &default_volume);

    // The helper already saves the default if the file, its JSON or the number is missing
    if(!audio_output_is_volume_valid(volume)) {
        FURI_LOG_W(TAG, "Invalid volume in settings: %f, saving default", (double)volume);
        volume = default_volume;
        json_config_write_single_number(AUDIO_CONFIG_FILE, "volume", volume);
    }

    instance->volume = volume;
}

static Audio* audio_alloc(void) {
    Audio* instance = malloc(sizeof(Audio));

    instance->event_loop = furi_event_loop_alloc();
    instance->message_queue = furi_message_queue_alloc(AUDIO_MAX_MESSAGES, sizeof(AudioMessage));
    instance->event_pubsub = furi_pubsub_alloc();
    instance->status = furi_state_alloc(sizeof(AudioStatus));
    instance->storage = furi_record_open(RECORD_STORAGE);
    instance->stream_start_timer = furi_event_loop_timer_alloc(
        instance->event_loop,
        audio_stream_start_timer_callback,
        FuriEventLoopTimerTypeOnce,
        instance);

    instance->decoder = audio_decoder_alloc(
        instance->event_loop, AUDIO_PRIMING_SAMPLES, audio_on_decoder_ready_callback, instance);

    instance->amplifier =
        audio_amplifier_alloc(instance->event_loop, audio_on_amplifier_ready_callback, instance);

    audio_load_settings(instance);

    instance->output = audio_output_alloc(
        instance->decoder, instance->volume, audio_on_output_finished_callback, instance);

    furi_event_loop_subscribe_message_queue(
        instance->event_loop,
        instance->message_queue,
        FuriEventLoopEventIn,
        audio_message_queue_callback,
        instance);

    furi_event_loop_set_custom_event_callback(
        instance->event_loop, audio_custom_event_callback, instance);

    furi_record_create(RECORD_AUDIO, instance);

    return instance;
}

int32_t audio_srv(void* p) {
    UNUSED(p);

    Audio* instance = audio_alloc();
    furi_event_loop_run(instance->event_loop);

    return 0;
}
