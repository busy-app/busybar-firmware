#include "audio_i.h"

#include <furi_hal_sai.h>
#include <json_helper.h>

typedef void (*AudioApiMessageHandler)(Audio* instance, AudioMessage* api_message);

static bool audio_enable_amplifier(Audio* instance) {
    const bool was_amplifier_enabled = instance->is_amplifier_enabled;

    if(instance->is_amplifier_enabled) {
        if(furi_event_loop_timer_is_running(instance->cooldown_timer)) {
            AUDIO_TRACE("Amplifier disable aborted");
            furi_event_loop_timer_stop(instance->cooldown_timer);
        }

    } else {
        AUDIO_TRACE("Amplifier enabled");
        furi_hal_sai_enable_amplifier();
        instance->is_amplifier_enabled = true;
    }

    return was_amplifier_enabled;
}

static void audio_disable_amplifier(Audio* instance) {
    if(instance->is_amplifier_enabled) {
        if(!furi_event_loop_timer_is_running(instance->cooldown_timer)) {
            AUDIO_TRACE("Amplifier disable scheduled");
            furi_event_loop_timer_start(
                instance->cooldown_timer, furi_ms_to_ticks(AUDIO_AMPLIFIER_COOLDOWN_MS));
        }
    }
}

static void audio_on_output_finished_callback(void* context) {
    furi_assert(context);
    Audio* instance = context;
    furi_event_loop_set_custom_event(instance->event_loop, AudioCustomEventOutputFinished);
}

static void audio_on_stream_event_callback(AudioStreamEvent event, void* context) {
    furi_assert(context);
    Audio* instance = context;

    static const AudioCustomEvent custom_events[] = {
        [AudioStreamEventReady] = AudioCustomEventStreamReady,
        [AudioStreamEventStateChanged] = AudioCustomEventStreamStateChanged,
        [AudioStreamEventFinished] = AudioCustomEventStreamFinished,
    };

    static_assert(COUNT_OF(custom_events) == AudioStreamEventMax);

    furi_event_loop_set_custom_event(instance->event_loop, custom_events[event]);
}

static bool audio_has_playback(const AudioPlayback* playback) {
    return playback->file_format || playback->url;
}

static void audio_close_playback(AudioPlayback* playback) {
    if(playback->file_format) {
        audio_format_free(playback->file_format);
        audio_source_free(playback->file_source);
    }

    if(playback->url) {
        free(playback->url);
    }

    memset(playback, 0, sizeof(AudioPlayback));
}

static const AudioPlayback* audio_get_newest_playback(const Audio* instance) {
    return audio_has_playback(&instance->queued) ? &instance->queued : &instance->current;
}

static AudioStatus audio_calculate_status(const Audio* instance) {
    const AudioPlayback* playback = audio_get_newest_playback(instance);

    AudioStatus status = {
        .state = AudioStateIdle,
        .playback_id = playback->id,
    };

    if(playback->file_format) {
        status.state = AudioStatePlaying;

    } else if(playback->url) {
        const bool is_receiving = playback->is_output_started &&
                                  audio_stream_get_state(instance->stream) ==
                                      AudioStreamStateReceiving;
        status.state = is_receiving ? AudioStatePlaying : AudioStateConnecting;
    }

    return status;
}

/* Must be called before publishing an event or releasing an API caller: they may read the status */
static void audio_update_status(Audio* instance) {
    const AudioStatus status = audio_calculate_status(instance);

    AudioStatus previous_status;
    furi_state_get(instance->status, &previous_status);

    if(status.state != previous_status.state ||
       status.playback_id != previous_status.playback_id) {
        furi_state_set(instance->status, &status);
    }
}

static void audio_end_playback(Audio* instance, AudioPlayback* playback) {
    if(audio_has_playback(playback)) {
        AudioEvent pub_event = {
            .type = AudioEventTypePlayEnd,
            .play_end =
                {
                    .playback_id = playback->id,
                    .error = playback->error,
                },
        };
        audio_close_playback(playback);
        audio_update_status(instance);
        furi_pubsub_publish(instance->event_pubsub, &pub_event);
    }
}

static AudioPlaybackId audio_get_next_playback_id(Audio* instance) {
    return ++instance->last_playback_id;
}

/* The output starts once the decoder is ready, see audio_start_output(). */
static void audio_start_queued_playback(Audio* instance) {
    furi_check(instance->playback_state == AudioPlaybackStateIdle);
    furi_assert(!audio_has_playback(&instance->current));

    if(audio_has_playback(&instance->queued)) {
        AUDIO_TRACE("Loading queued playback");

        instance->current = instance->queued;
        instance->queued = (AudioPlayback){0};
        instance->playback_state = AudioPlaybackStatePriming;

        if(instance->current.file_format) {
            audio_decoder_start(instance->decoder, instance->current.file_format);
        } else {
            audio_decoder_start_external(instance->decoder);
            instance->is_stream_finished = false;
            instance->stream = audio_stream_alloc(
                instance->current.url, instance->decoder, audio_on_stream_event_callback, instance);
        }

    } else {
        AUDIO_TRACE("Nothing queued to play");
        audio_disable_amplifier(instance);
    }
}

static AudioError audio_get_stream_error(const AudioStream* stream) {
    static const AudioError errors[] = {
        [AudioStreamErrorNone] = AudioErrorNone,
        [AudioStreamErrorConnection] = AudioErrorConnection,
        [AudioStreamErrorRedirect] = AudioErrorRedirect,
        [AudioStreamErrorHttpStatus] = AudioErrorHttpStatus,
        [AudioStreamErrorFormat] = AudioErrorFormat,
        [AudioStreamErrorInterrupted] = AudioErrorInterrupted,
    };

    static_assert(COUNT_OF(errors) == AudioStreamErrorMax);

    return errors[audio_stream_get_error(stream)];
}

static void audio_complete_current_playback(Audio* instance) {
    if(instance->stream) {
        if(instance->current.error == AudioErrorNone && !instance->is_stop_requested) {
            instance->current.error = audio_get_stream_error(instance->stream);
        }

        audio_stream_free(instance->stream);
        instance->stream = NULL;
    } else {
        audio_decoder_stop(instance->decoder);
    }

    AudioPlayback dropped = {0};

    if(instance->is_stop_requested) {
        instance->is_stop_requested = false;
        dropped = instance->queued;
        instance->queued = (AudioPlayback){0};
    }

    instance->playback_state = AudioPlaybackStateIdle;
    audio_end_playback(instance, &instance->current);
    audio_end_playback(instance, &dropped);

    audio_start_queued_playback(instance);
}

/* The output must be stopped. The queued playback, if any, is started after the current one. */
static void audio_finish_current_playback(Audio* instance) {
    if(instance->stream && !instance->is_stream_finished) {
        // The stream may be busy for a while, see audio_handle_stream_finished()
        audio_stream_abort(instance->stream);
        instance->playback_state = AudioPlaybackStateStopping;
    } else {
        audio_complete_current_playback(instance);
    }
}

static void audio_start_output(Audio* instance) {
    furi_assert(instance->playback_state == AudioPlaybackStatePriming);

    if(audio_output_start(instance->output)) {
        AUDIO_TRACE("Output started");
        instance->playback_state = AudioPlaybackStatePlaying;
        instance->current.is_output_started = true;
        audio_update_status(instance);

        AudioEvent pub_event = {
            .type = AudioEventTypePlayStart,
            .play_start =
                {
                    .playback_id = instance->current.id,
                },
        };
        furi_pubsub_publish(instance->event_pubsub, &pub_event);
    } else {
        FURI_LOG_E(TAG, "Nothing to play: no audio");

        if(instance->stream) {
            instance->current.error = audio_get_stream_error(instance->stream);
        }

        if(instance->current.error == AudioErrorNone) {
            instance->current.error = AudioErrorFormat;
        }

        audio_finish_current_playback(instance);
    }
}

static void audio_on_decoder_ready_callback(void* context) {
    furi_assert(context);
    audio_start_output(context);
}

static void audio_warmup_timer_callback(void* context) {
    furi_assert(context);
    Audio* instance = context;

    AUDIO_TRACE("Amplifier warmup done");
    audio_start_queued_playback(instance);
}

static void audio_cooldown_timer_callback(void* context) {
    furi_assert(context);

    Audio* instance = context;
    furi_check(instance->is_amplifier_enabled);

    AUDIO_TRACE("Amplifier disabled");
    furi_hal_sai_disable_amplifier();
    instance->is_amplifier_enabled = false;
}

/* Only the newest stream can be waiting: accepting it has ended the older ones */
static void audio_stream_start_timer_callback(void* context) {
    furi_assert(context);
    Audio* instance = context;

    if(instance->queued.url) {
        FURI_LOG_E(TAG, "Stream has not started in time");
        instance->queued.error = AudioErrorTimeout;
        audio_end_playback(instance, &instance->queued);

    } else if(instance->current.url && instance->playback_state == AudioPlaybackStatePriming) {
        FURI_LOG_E(TAG, "Stream has not started in time");
        instance->current.error = AudioErrorTimeout;
        audio_finish_current_playback(instance);
    }
}

static void audio_schedule_queued_playback(Audio* instance) {
    if(instance->playback_state == AudioPlaybackStatePlaying) {
        // next file will be played after the output has finished fading out the current one
        audio_output_fade_out(instance->output);

    } else if(instance->playback_state == AudioPlaybackStatePriming) {
        // nothing has been played yet, the amplifier is warmed up
        audio_finish_current_playback(instance);

    } else if(instance->playback_state == AudioPlaybackStateStopping) {
        // will be played after the current stream has finished

    } else {
        const bool was_amplifier_enabled = audio_enable_amplifier(instance);

        if(was_amplifier_enabled) {
            if(furi_event_loop_timer_is_running(instance->warmup_timer)) {
                // warmup already in progress, start playing after it completes
            } else {
                // amplifier is warmed up, start playing immediately
                audio_start_queued_playback(instance);
            }
        } else {
            // amplifier disabled, begin warmup and start playing after it
            furi_event_loop_timer_start(
                instance->warmup_timer, furi_ms_to_ticks(AUDIO_AMPLIFIER_WARMUP_MS));
        }
    }
}

/* Takes ownership of the contents of the playback */
static AudioPlayResult audio_play_playback(Audio* instance, AudioPlayback playback) {
    playback.id = audio_get_next_playback_id(instance);

    AudioPlayback replaced = instance->queued;
    instance->queued = playback;
    instance->is_stop_requested = false;

    audio_update_status(instance);
    audio_end_playback(instance, &replaced);
    audio_schedule_queued_playback(instance);

    return (AudioPlayResult){.error = AudioErrorNone, .playback_id = playback.id};
}

static AudioError
    audio_open_file(Audio* instance, const char* file_name, AudioPlayback* out_playback) {
    AudioError error = AudioErrorNone;

    do {
        AudioSource* source = audio_source_file_alloc(instance->storage, file_name);

        if(!source) {
            error = AudioErrorFile;
            break;
        }

        AudioFormat* format = audio_format_alloc(source, file_name, NULL);

        if(!format) {
            error = AudioErrorFormat;
            audio_source_free(source);
            break;
        }

        out_playback->file_source = source;
        out_playback->file_format = format;
    } while(false);

    return error;
}

static AudioPlayResult
    audio_play_file_internal(Audio* instance, const char* file_name, bool is_notification) {
    AudioPlayback playback = {.is_notification = is_notification};
    AudioPlayResult result = {.error = audio_open_file(instance, file_name, &playback)};

    if(result.error == AudioErrorNone) {
        result = audio_play_playback(instance, playback);
    }

    return result;
}

static void audio_play_file_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessagePlayFile* message = &api_message->play_file;
    furi_assert(message->out_result);

    *message->out_result = audio_play_file_internal(instance, message->file_name, false);
}

static bool audio_can_play_notification(const Audio* instance) {
    const AudioPlayback* playback = audio_get_newest_playback(instance);
    return !audio_has_playback(playback) || playback->is_notification;
}

static void
    audio_play_notification_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessagePlayFile* message = &api_message->play_notification;
    furi_assert(message->out_result);

    if(audio_can_play_notification(instance)) {
        *message->out_result = audio_play_file_internal(instance, message->file_name, true);
    } else {
        *message->out_result = (AudioPlayResult){.error = AudioErrorBusy};
    }
}

static void audio_play_url_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessagePlayUrl* message = &api_message->play_url;
    furi_assert(message->out_result);

    furi_event_loop_timer_start(
        instance->stream_start_timer, furi_ms_to_ticks(AUDIO_STREAM_START_TIMEOUT_MS));

    *message->out_result = audio_play_playback(instance, (AudioPlayback){.url = message->url});
}

static void audio_stop_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessageStop* message = &api_message->stop;
    furi_assert(message->out_is_playing);

    const bool is_playing = instance->playback_state != AudioPlaybackStateIdle ||
                            audio_has_playback(&instance->queued);

    if(instance->playback_state == AudioPlaybackStatePlaying) {
        // The queued playback ends together with the current one, once the output is silent
        audio_output_fade_out(instance->output);
        instance->is_stop_requested = true;
    } else if(instance->playback_state == AudioPlaybackStatePriming) {
        instance->is_stop_requested = true;
        audio_finish_current_playback(instance);
    } else if(instance->playback_state == AudioPlaybackStateStopping) {
        instance->is_stop_requested = true;
    } else {
        // Output never started, the amplifier is disabled after the warmup finds nothing to play
        audio_end_playback(instance, &instance->queued);
    }

    *message->out_is_playing = is_playing;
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

static void audio_handle_output_finished(Audio* instance) {
    furi_assert(instance->playback_state == AudioPlaybackStatePlaying);

    AUDIO_TRACE("Output finished");
    audio_finish_current_playback(instance);
}

static void audio_handle_stream_ready(Audio* instance) {
    // The stream may have been stopped in the meantime
    if(instance->playback_state == AudioPlaybackStatePriming && instance->stream) {
        audio_start_output(instance);
    }
}

static void audio_handle_stream_finished(Audio* instance) {
    furi_assert(instance->stream);

    AUDIO_TRACE("Stream finished");
    instance->is_stream_finished = true;

    if(instance->playback_state == AudioPlaybackStateStopping) {
        audio_complete_current_playback(instance);
    }
}

static void audio_custom_event_callback(uint32_t events, void* context) {
    furi_assert(context);
    Audio* instance = context;

    /* The event loop may re-arm its notify flag after the event bits were already drained */
    if(events & AudioCustomEventOutputFinished) {
        audio_handle_output_finished(instance);
    }

    if(events & AudioCustomEventStreamReady) {
        audio_handle_stream_ready(instance);
    }

    if(events & AudioCustomEventStreamStateChanged) {
        audio_update_status(instance);
    }

    if(events & AudioCustomEventStreamFinished) {
        audio_handle_stream_finished(instance);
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
    instance->warmup_timer = furi_event_loop_timer_alloc(
        instance->event_loop, audio_warmup_timer_callback, FuriEventLoopTimerTypeOnce, instance);
    instance->cooldown_timer = furi_event_loop_timer_alloc(
        instance->event_loop, audio_cooldown_timer_callback, FuriEventLoopTimerTypeOnce, instance);
    instance->stream_start_timer = furi_event_loop_timer_alloc(
        instance->event_loop,
        audio_stream_start_timer_callback,
        FuriEventLoopTimerTypeOnce,
        instance);

    instance->decoder = audio_decoder_alloc(
        instance->event_loop, AUDIO_PRIMING_SAMPLES, audio_on_decoder_ready_callback, instance);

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
