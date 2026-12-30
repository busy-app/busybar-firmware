#include "audio_output_i.h"

#include <core/thread.h>

typedef void (*AudioOutputMessageHandler)(AudioOutput* instance, AudioOutputMessage* message);

static void audio_output_sai_callback(FuriHalSaiEvent event, void* context) {
    furi_assert(context);
    AudioOutput* instance = context;
    furi_event_loop_set_custom_event(instance->event_loop, 1UL << event);
}

static FURI_ALWAYS_INLINE float
    audio_output_get_effective_volume(const AudioOutput* instance, float volume) {
    // The fade lengths are whole numbers of samples on purpose, so their integer division is wanted
    // NOLINTNEXTLINE(bugprone-integer-division)
    return volume * ((float)instance->fade_position / AUDIO_OUTPUT_FADE_SCALE);
}

static FURI_ALWAYS_INLINE void audio_output_update_fade_position(AudioOutput* instance) {
    if(instance->fade_direction == AudioOutputFadeDirectionIn) {
        instance->fade_position += AUDIO_OUTPUT_FADE_IN_STEP;
    } else if(instance->fade_direction == AudioOutputFadeDirectionOut) {
        instance->fade_position -= AUDIO_OUTPUT_FADE_OUT_STEP;
    } else {
        furi_crash("Invalid AudioOutputFadeDirection value");
    }

    instance->fade_position = CLAMP(instance->fade_position, AUDIO_OUTPUT_FADE_SCALE, 0);
}

static void
    audio_output_adjust_volume(AudioOutput* instance, int16_t* samples, size_t samples_count) {
    const float volume = atomic_load_explicit(&instance->volume, memory_order_relaxed);

    for(size_t i = 0; i < samples_count; i++) {
        samples[i] = roundf(samples[i] * audio_output_get_effective_volume(instance, volume));
        audio_output_update_fade_position(instance);
    }
}

static int16_t* audio_output_get_buffer_part(
    AudioOutput* instance,
    AudioOutputBufferPart buffer_part,
    size_t* out_samples_count) {
    int16_t* part = NULL;

    if(buffer_part == AudioOutputBufferPartWhole) {
        part = instance->buffer;
        *out_samples_count = AUDIO_OUTPUT_BUFFER_DEPTH;
    } else if(buffer_part == AudioOutputBufferPartFirstHalf) {
        part = instance->buffer;
        *out_samples_count = AUDIO_OUTPUT_BUFFER_DEPTH / 2;
    } else if(buffer_part == AudioOutputBufferPartSecondHalf) {
        part = &instance->buffer[AUDIO_OUTPUT_BUFFER_DEPTH / 2];
        *out_samples_count = AUDIO_OUTPUT_BUFFER_DEPTH / 2;
    } else {
        furi_crash("Invalid buffer part");
    }

    return part;
}

/* Applies fade-out to the remaining samples that SAI may have not played yet */
static void audio_output_fade_out_tail(AudioOutput* instance, size_t end_position) {
    for(int32_t i = 0; i < AUDIO_OUTPUT_FADE_OUT_SAMPLES; i++) {
        const size_t position =
            (end_position + AUDIO_OUTPUT_BUFFER_DEPTH - 1 - i) % AUDIO_OUTPUT_BUFFER_DEPTH;
        const int32_t sample = instance->buffer[position];

        instance->buffer[position] = sample * i / AUDIO_OUTPUT_FADE_OUT_SAMPLES;
    }
}

static bool audio_output_check_underrun(AudioOutput* instance, AudioDecoderReadStatus status) {
    bool is_underrun_start = false;

    const bool is_underrun = (status == AudioDecoderReadStatusUnderrun);
    if(instance->is_underrun != is_underrun) {
        // Fades the sound in again from silence after an underrun
        // or makes the output silent if it was already fading out
        if(!is_underrun) {
            instance->fade_position = 0;
        }

        instance->is_underrun = is_underrun_start = is_underrun;
    }

    return is_underrun_start;
}

static AudioDecoderReadResult
    audio_output_read_samples(AudioOutput* instance, int16_t* destination, size_t samples_count) {
    const AudioDecoderReadResult result =
        audio_decoder_read(instance->decoder, destination, samples_count);
    const size_t read_count = result.samples_count;

    if(read_count < samples_count) {
        memset(&destination[read_count], 0, (samples_count - read_count) * sizeof(destination[0]));
    }

    if(audio_output_check_underrun(instance, result.status)) {
        const size_t end_pos = &destination[read_count] - instance->buffer;
        audio_output_fade_out_tail(instance, end_pos);
        FURI_LOG_W(TAG, "Decoder underrun");
    }

    return result;
}

static bool audio_output_load_samples(AudioOutput* instance, AudioOutputBufferPart buffer_part) {
    bool should_play = false;

    if(instance->state != AudioOutputStateDraining) {
        size_t samples_count;
        int16_t* destination = audio_output_get_buffer_part(instance, buffer_part, &samples_count);
        const AudioDecoderReadResult result =
            audio_output_read_samples(instance, destination, samples_count);

        if(result.samples_count > 0) {
            should_play = true;

        } else if(result.status == AudioDecoderReadStatusUnderrun) {
            // Play silence and keep waiting for the decoder
            should_play = true;

        } else if(instance->state == AudioOutputStateRunning) {
            instance->state = AudioOutputStateDraining;
            should_play = true;
        }

        if(should_play) {
            // The padding counts too, so that a fade-out ends even while the decoder stalls
            audio_output_adjust_volume(instance, destination, samples_count);
        }
    }

    return should_play;
}

/* A refill that ends after the DMA has entered the refilled half outputs stale samples. */
static void audio_output_check_refill_deadline(AudioOutputBufferPart buffer_part) {
    const uint32_t position = furi_hal_sai_get_position();
    const bool is_in_first_half = position < AUDIO_OUTPUT_BUFFER_DEPTH / 2;

    if((buffer_part == AudioOutputBufferPartFirstHalf) == is_in_first_half) {
        FURI_LOG_W(TAG, "SAI underrun: late buffer refill, DMA at sample %lu", position);
    }
}

static bool audio_output_is_faded_out(const AudioOutput* instance) {
    return instance->fade_direction == AudioOutputFadeDirectionOut && instance->fade_position == 0;
}

static void audio_output_stop(AudioOutput* instance) {
    furi_hal_sai_stop();
    instance->state = AudioOutputStateStopped;
    instance->callback(instance->context);
}

static void audio_output_refill_buffer(AudioOutput* instance, AudioOutputBufferPart buffer_part) {
    bool should_stop = false;

    if(audio_output_is_faded_out(instance)) {
        should_stop = true;

    } else {
        // Whole buffer is pending only if this thread missed one half or more
        if(buffer_part == AudioOutputBufferPartWhole) {
            FURI_LOG_W(TAG, "Possible SAI underrun");
        }

        if(!audio_output_load_samples(instance, buffer_part)) {
            should_stop = true;
        } else if(buffer_part != AudioOutputBufferPartWhole) {
            audio_output_check_refill_deadline(buffer_part);
        }
    }

    if(should_stop) {
        audio_output_stop(instance);
    }
}

static void audio_output_custom_event_callback(uint32_t events, void* context) {
    furi_assert(context);
    AudioOutput* instance = context;
    const AudioOutputBufferPart buffer_part = events & AudioOutputBufferPartWhole;

    /* The event loop may re-arm its notify flag after the event bits were already drained,
     * and the SAI may have set an event right before it was stopped */
    if(buffer_part != AudioOutputBufferPartNone && instance->state != AudioOutputStateStopped) {
        audio_output_refill_buffer(instance, buffer_part);
    }
}

static void
    audio_output_start_message_handler(AudioOutput* instance, AudioOutputMessage* message) {
    furi_assert(instance->state == AudioOutputStateStopped);
    furi_assert(message->start.out_is_started);

    instance->fade_position = 0;
    instance->fade_direction = AudioOutputFadeDirectionIn;
    instance->is_underrun = false;

    const bool is_started = audio_output_load_samples(instance, AudioOutputBufferPartWhole);

    if(is_started) {
        furi_hal_sai_start();
        instance->state = AudioOutputStateRunning;
    }

    *message->start.out_is_started = is_started;
}

static void
    audio_output_fade_out_message_handler(AudioOutput* instance, AudioOutputMessage* message) {
    UNUSED(message);

    if(instance->state != AudioOutputStateStopped) {
        instance->fade_direction = AudioOutputFadeDirectionOut;
    }
}

static const AudioOutputMessageHandler audio_output_message_handlers[] = {
    [AudioOutputMessageTypeStart] = audio_output_start_message_handler,
    [AudioOutputMessageTypeFadeOut] = audio_output_fade_out_message_handler,
};

static_assert(COUNT_OF(audio_output_message_handlers) == AudioOutputMessageTypeMax);

static void audio_output_message_queue_callback(FuriEventLoopObject* object, void* context) {
    furi_assert(context);
    AudioOutput* instance = context;
    furi_assert(object == instance->message_queue);

    AudioOutputMessage message;
    while(furi_message_queue_get(instance->message_queue, &message, 0) == FuriStatusOk) {
        furi_check(message.type < AudioOutputMessageTypeMax);
        audio_output_message_handlers[message.type](instance, &message);
        api_lock_unlock(message.lock);
    }
}

static int32_t audio_output_thread_callback(void* context) {
    furi_assert(context);
    AudioOutput* instance = context;

    instance->event_loop = furi_event_loop_alloc();

    furi_event_loop_subscribe_message_queue(
        instance->event_loop,
        instance->message_queue,
        FuriEventLoopEventIn,
        audio_output_message_queue_callback,
        instance);

    furi_event_loop_set_custom_event_callback(
        instance->event_loop, audio_output_custom_event_callback, instance);

    furi_hal_sai_set_buffer(instance->buffer, COUNT_OF(instance->buffer));
    furi_hal_sai_set_callback(audio_output_sai_callback, instance);

    furi_event_loop_run(instance->event_loop);

    return 0;
}

AudioOutput* audio_output_alloc(
    AudioDecoder* decoder,
    float volume,
    AudioOutputFinishedCallback callback,
    void* context) {
    furi_check(decoder);
    furi_check(audio_output_is_volume_valid(volume));
    furi_check(callback);

    AudioOutput* instance = malloc(sizeof(AudioOutput));

    instance->message_queue =
        furi_message_queue_alloc(AUDIO_OUTPUT_MAX_MESSAGES, sizeof(AudioOutputMessage));
    instance->decoder = decoder;
    instance->callback = callback;
    instance->context = context;
    instance->volume = volume;

    FuriThread* thread = furi_thread_alloc_service(
        AUDIO_OUTPUT_THREAD_NAME, AUDIO_OUTPUT_STACK_SIZE, audio_output_thread_callback, instance);
    // Each half of the DMA buffer must be refilled before the SAI has played the other one
    furi_thread_set_priority(thread, FuriThreadPriorityHigh);
    furi_thread_start(thread);

    return instance;
}
