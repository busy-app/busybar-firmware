#include "audio_i.h"

#include <furi_hal_sai.h>
#include <json_helper.h>

typedef bool (*AudioApiMessageHandler)(Audio* instance, AudioMessage* api_message);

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

static void audio_close_playback(AudioPlayback* playback) {
    if(playback->file) {
        audio_file_close(playback->file);
    }

    memset(playback, 0, sizeof(AudioPlayback));
}

static void audio_end_playback(Audio* instance, AudioPlayback* playback) {
    if(playback->file) {
        AudioEvent pub_event = {
            .type = AudioEventTypePlayEnd,
            .play_end =
                {
                    .playback_id = playback->id,
                },
        };
        audio_close_playback(playback);
        furi_pubsub_publish(instance->event_pubsub, &pub_event);
    }
}

static AudioPlaybackId audio_get_next_playback_id(Audio* instance) {
    return ++instance->last_playback_id;
}

static void audio_finish_current_playback(Audio* instance) {
    if(instance->current.file) {
        audio_decoder_stop(instance->decoder);
    }

    instance->playback_state = AudioPlaybackStateIdle;
    audio_end_playback(instance, &instance->current);
}

/* The output starts once the decoder is ready, see audio_on_decoder_ready_callback(). */
static void audio_start_queued_playback(Audio* instance) {
    furi_check(instance->playback_state == AudioPlaybackStateIdle);
    furi_assert(!instance->current.file);

    bool success = false;

    do {
        if(!instance->queued.file) {
            AUDIO_TRACE("No queued file to play");
            break;
        }

        AUDIO_TRACE("Loading queued file");

        instance->current = instance->queued;
        instance->queued = (AudioPlayback){0};

        audio_decoder_start(instance->decoder, instance->current.file);
        instance->playback_state = AudioPlaybackStatePriming;
        success = true;
    } while(false);

    if(!success) {
        audio_disable_amplifier(instance);
    }
}

static void audio_on_decoder_ready_callback(void* context) {
    furi_assert(context);
    Audio* instance = context;
    furi_assert(instance->playback_state == AudioPlaybackStatePriming);

    if(audio_output_start(instance->output)) {
        AUDIO_TRACE("Output started");
        instance->playback_state = AudioPlaybackStatePlaying;
    } else {
        FURI_LOG_E(TAG, "Failed to load file data");
        audio_disable_amplifier(instance);
        audio_finish_current_playback(instance);
    }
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

static void audio_play_queued_file(Audio* instance) {
    if(instance->playback_state == AudioPlaybackStatePlaying) {
        // next file will be played after the output has finished fading out the current one
        audio_output_fade_out(instance->output);

    } else if(instance->playback_state == AudioPlaybackStatePriming) {
        // nothing has been played yet, the amplifier is warmed up
        audio_finish_current_playback(instance);
        audio_start_queued_playback(instance);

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

static bool audio_play_file_api_message_handler(Audio* instance, AudioMessage* api_message) {
    const AudioMessagePlayFile* message = &api_message->play_file;
    furi_assert(message->out_result);

    AudioPlayResult result = {0};
    AudioFile* file = audio_file_open(instance->storage, message->file_name);

    if(file) {
        const AudioPlaybackId queued_id = audio_get_next_playback_id(instance);

        audio_end_playback(instance, &instance->queued);
        instance->queued = (AudioPlayback){.file = file, .id = queued_id};
        instance->should_drop_queued = false;

        audio_play_queued_file(instance);
        result = (AudioPlayResult){.is_success = true, .playback_id = queued_id};
    }

    *message->out_result = result;
    return result.is_success;
}

static bool audio_stop_api_message_handler(Audio* instance, AudioMessage* api_message) {
    UNUSED(api_message);

    const bool is_playing = instance->playback_state != AudioPlaybackStateIdle ||
                            instance->queued.file;

    if(instance->playback_state == AudioPlaybackStatePlaying) {
        // The queued playback ends together with the current one, once the output is silent
        audio_output_fade_out(instance->output);
        instance->should_drop_queued = true;
    } else if(instance->playback_state == AudioPlaybackStatePriming) {
        audio_finish_current_playback(instance);
        audio_end_playback(instance, &instance->queued);
        audio_disable_amplifier(instance);
    } else {
        // Output never started, the amplifier is disabled after the warmup finds nothing to play
        audio_end_playback(instance, &instance->queued);
    }

    return is_playing;
}

static bool audio_update_volume_api_message_handler(Audio* instance, AudioMessage* api_message) {
    UNUSED(api_message);

    // Every caller stores the volume before sending: the last message sees the last value
    const float volume = atomic_load_explicit(&instance->volume, memory_order_relaxed);

    audio_output_set_volume(instance->output, volume);
    json_config_write_single_number(AUDIO_CONFIG_FILE, "volume", volume);

    AudioEvent pub_event = {.type = AudioEventTypeVolumeUpdate};
    furi_pubsub_publish(instance->event_pubsub, &pub_event);

    return true;
}

static const AudioApiMessageHandler audio_api_message_handlers[] = {
    [AudioMessageTypePlayFile] = audio_play_file_api_message_handler,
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

        const bool result = audio_api_message_handlers[type](instance, &api_message);

        if(api_message.result != NULL) {
            *api_message.result = result;
        }

        if(api_message.lock != NULL) {
            api_lock_unlock(api_message.lock);
        }
    }
}

static void audio_handle_output_finished(Audio* instance) {
    furi_assert(instance->playback_state == AudioPlaybackStatePlaying);

    AUDIO_TRACE("Output finished");
    audio_finish_current_playback(instance);

    if(instance->should_drop_queued) {
        instance->should_drop_queued = false;
        audio_end_playback(instance, &instance->queued);
    }

    audio_start_queued_playback(instance);
}

static void audio_custom_event_callback(uint32_t events, void* context) {
    furi_assert(context);
    Audio* instance = context;

    /* event loop may re-arm its notify flag after event bits were already drained */
    if(events & AudioCustomEventOutputFinished) {
        audio_handle_output_finished(instance);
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
    instance->storage = furi_record_open(RECORD_STORAGE);
    instance->warmup_timer = furi_event_loop_timer_alloc(
        instance->event_loop, audio_warmup_timer_callback, FuriEventLoopTimerTypeOnce, instance);
    instance->cooldown_timer = furi_event_loop_timer_alloc(
        instance->event_loop, audio_cooldown_timer_callback, FuriEventLoopTimerTypeOnce, instance);

    instance->decoder = audio_decoder_alloc(
        instance->event_loop, AUDIO_OUTPUT_BUFFER_DEPTH, audio_on_decoder_ready_callback, instance);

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
