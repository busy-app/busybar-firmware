#include "audio_output.h"

#include <furi.h>
#include <furi_hal_sai.h>
#include <stdatomic.h>

#include <toolbox/api_lock.h>

#define TAG "AudioOutput"

#define AUDIO_OUTPUT_THREAD_NAME "AudioOutput"
/* A warning logged to the CLI log stream takes ~800 bytes of stack */
#define AUDIO_OUTPUT_STACK_SIZE  (2 * 1024UL)

#define AUDIO_OUTPUT_MAX_MESSAGES (4)

#define AUDIO_OUTPUT_SAMPLE_RATE (44100)
#define AUDIO_OUTPUT_SAMPLE_SIZE (sizeof(int16_t))

#define AUDIO_OUTPUT_VOLUME_MIN (0.0F)
#define AUDIO_OUTPUT_VOLUME_MAX (1.0F)

/**
 * Fade envelope:
 *
 * amplitude
 *     ^
 *     |     _____________________________________
 *     |    /                                     \
 *     |   /                                       \
 *     |  /                                         \
 *     | /                                           \
 *     |/                                             \
 * ----+--------------------------------------------------------------> time
 *     | in |            full volume             | out |
 *     |                                               |
 *     | <-- start of playback     end of playback --> |
 */
#define AUDIO_OUTPUT_FADE_SAMPLES  (AUDIO_OUTPUT_SAMPLE_RATE / 10)
#define AUDIO_OUTPUT_FADE_IN_RATE  (100)
#define AUDIO_OUTPUT_FADE_OUT_RATE (10)

typedef enum {
    AudioOutputBufferIndexNone = 0,
    AudioOutputBufferIndexPing = (1UL << FuriHalSaiEventHalfTransfer),
    AudioOutputBufferIndexPong = (1UL << FuriHalSaiEventTransferComplete),
    AudioOutputBufferIndexBoth = (AudioOutputBufferIndexPing | AudioOutputBufferIndexPong),
} AudioOutputBufferIndex;

typedef enum {
    AudioOutputStateStopped, /**< The SAI is stopped */
    AudioOutputStateRunning, /**< The SAI plays the decoded samples */
    AudioOutputStateDraining, /**< The file has ended, the SAI plays the last samples */
    AudioOutputStateMax,
} AudioOutputState;

typedef enum {
    AudioOutputFadeDirectionIn, /**< Raise volume */
    AudioOutputFadeDirectionOut, /**< Lower volume */
    AudioOutputFadeDirectionMax,
} AudioOutputFadeDirection;

typedef enum {
    AudioOutputMessageTypeStart,
    AudioOutputMessageTypeFadeOut,
    AudioOutputMessageTypeExit,
    AudioOutputMessageTypeMax,
} AudioOutputMessageType;

typedef struct {
    bool* out_is_started;
} AudioOutputMessageStart;

typedef struct {
    AudioOutputMessageType type;
    FuriApiLock lock;
    union {
        AudioOutputMessageStart start;
    };
} AudioOutputMessage;

struct AudioOutput {
    FuriThread* thread;
    FuriMessageQueue* message_queue;
    AudioDecoder* decoder;

    AudioOutputFinishedCallback callback;
    void* context;

    /* Written by the owner thread, read by the output thread */
    _Atomic float volume;

    /* Owned by the output thread */
    FuriEventLoop* event_loop;
    AudioOutputState state;
    AudioOutputFadeDirection fade_direction;
    int32_t fade_counter;
    int16_t buffer[AUDIO_OUTPUT_BUFFER_DEPTH];
};

typedef void (*AudioOutputMessageHandler)(AudioOutput* instance, AudioOutputMessage* message);

static void audio_output_sai_callback(FuriHalSaiEvent event, void* context) {
    furi_assert(context);
    AudioOutput* instance = context;
    furi_event_loop_set_custom_event(instance->event_loop, 1UL << event);
}

static FURI_ALWAYS_INLINE float
    audio_output_get_effective_volume(const AudioOutput* instance, float volume) {
    return volume * ((float)instance->fade_counter / AUDIO_OUTPUT_FADE_SAMPLES); // NOLINT
}

static FURI_ALWAYS_INLINE void audio_output_update_fade_counter(AudioOutput* instance) {
    if(instance->fade_direction == AudioOutputFadeDirectionIn) {
        instance->fade_counter += AUDIO_OUTPUT_FADE_IN_RATE;
    } else if(instance->fade_direction == AudioOutputFadeDirectionOut) {
        instance->fade_counter -= AUDIO_OUTPUT_FADE_OUT_RATE;
    } else {
        furi_crash("Invalid AudioOutputFadeDirection value");
    }

    instance->fade_counter = CLAMP(instance->fade_counter, AUDIO_OUTPUT_FADE_SAMPLES, 0);
}

static void
    audio_output_adjust_volume(AudioOutput* instance, int16_t* samples, size_t samples_count) {
    const float volume = atomic_load_explicit(&instance->volume, memory_order_relaxed);

    for(size_t i = 0; i < samples_count; i++) {
        samples[i] = roundf(samples[i] * audio_output_get_effective_volume(instance, volume));
        audio_output_update_fade_counter(instance);
    }
}

static bool audio_output_load_samples(AudioOutput* instance, AudioOutputBufferIndex buffer_index) {
    if(instance->state == AudioOutputStateDraining) {
        return false;
    }

    int16_t* samples;
    size_t samples_count;

    if(buffer_index == AudioOutputBufferIndexBoth) {
        samples = instance->buffer;
        samples_count = AUDIO_OUTPUT_BUFFER_DEPTH;

    } else {
        samples_count = AUDIO_OUTPUT_BUFFER_DEPTH / 2;

        if(buffer_index == AudioOutputBufferIndexPing) {
            samples = instance->buffer;
        } else if(buffer_index == AudioOutputBufferIndexPong) {
            samples = &instance->buffer[AUDIO_OUTPUT_BUFFER_DEPTH / 2];
        } else {
            furi_crash("Invalid buffer index");
        }
    }

    bool success = false;
    const AudioDecoderReadResult result =
        audio_decoder_read(instance->decoder, samples, samples_count);
    const size_t read_count = result.samples_count;

    if(read_count < samples_count) {
        memset(&samples[read_count], 0, (samples_count - read_count) * AUDIO_OUTPUT_SAMPLE_SIZE);

        if(result.status == AudioDecoderReadStatusUnderrun) {
            FURI_LOG_W(TAG, "Decoder underrun: %zu of %zu samples", read_count, samples_count);
        }
    }

    if(read_count > 0) {
        success = true;

    } else if(result.status == AudioDecoderReadStatusUnderrun) {
        // Play silence and keep waiting for the decoder
        success = true;

    } else if(instance->state == AudioOutputStateRunning) {
        instance->state = AudioOutputStateDraining;
        success = true;
    }

    if(success) {
        // The padding counts too, so that a fade-out ends even while the decoder stalls
        audio_output_adjust_volume(instance, samples, samples_count);
    }

    return success;
}

/* A refill that ends after the DMA has entered the refilled half outputs stale samples. */
static void audio_output_check_refill_deadline(AudioOutputBufferIndex buffer_index) {
    const uint32_t position = furi_hal_sai_get_position();
    const bool is_in_ping = position < AUDIO_OUTPUT_BUFFER_DEPTH / 2;

    if((buffer_index == AudioOutputBufferIndexPing) == is_in_ping) {
        FURI_LOG_W(TAG, "SAI underrun: late buffer refill, DMA at sample %lu", position);
    }
}

static void audio_output_stop(AudioOutput* instance) {
    furi_hal_sai_stop();
    instance->state = AudioOutputStateStopped;
    instance->callback(instance->context);
}

static void
    audio_output_refill_buffer(AudioOutput* instance, AudioOutputBufferIndex buffer_index) {
    /* SAI may have set an event right before it was stopped */
    if(instance->state == AudioOutputStateStopped) {
        return;
    }

    bool should_stop = false;

    if(instance->fade_direction == AudioOutputFadeDirectionOut && instance->fade_counter == 0) {
        should_stop = true;

    } else {
        if(buffer_index == AudioOutputBufferIndexBoth) {
            FURI_LOG_W(TAG, "Possible SAI underrun");
        }

        if(!audio_output_load_samples(instance, buffer_index)) {
            should_stop = true;
        } else if(buffer_index != AudioOutputBufferIndexBoth) {
            audio_output_check_refill_deadline(buffer_index);
        }
    }

    if(should_stop) {
        audio_output_stop(instance);
    }
}

static void audio_output_custom_event_callback(uint32_t events, void* context) {
    furi_assert(context);
    AudioOutput* instance = context;
    const AudioOutputBufferIndex buffer_index = events & AudioOutputBufferIndexBoth;

    /* event loop may re-arm its notify flag after event bits were already drained */
    if(buffer_index != AudioOutputBufferIndexNone) {
        audio_output_refill_buffer(instance, buffer_index);
    }
}

static void
    audio_output_start_message_handler(AudioOutput* instance, AudioOutputMessage* message) {
    furi_assert(instance->state == AudioOutputStateStopped);
    furi_assert(message->start.out_is_started);

    instance->fade_counter = 0;
    instance->fade_direction = AudioOutputFadeDirectionIn;

    const bool is_started = audio_output_load_samples(instance, AudioOutputBufferIndexBoth);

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

static void audio_output_exit_message_handler(AudioOutput* instance, AudioOutputMessage* message) {
    UNUSED(message);
    furi_assert(instance->state == AudioOutputStateStopped);

    furi_event_loop_stop(instance->event_loop);
}

static const AudioOutputMessageHandler audio_output_message_handlers[] = {
    [AudioOutputMessageTypeStart] = audio_output_start_message_handler,
    [AudioOutputMessageTypeFadeOut] = audio_output_fade_out_message_handler,
    [AudioOutputMessageTypeExit] = audio_output_exit_message_handler,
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

    furi_hal_sai_set_callback(NULL, NULL);

    furi_event_loop_unsubscribe(instance->event_loop, instance->message_queue);
    furi_event_loop_free(instance->event_loop);

    return 0;
}

static void audio_output_send_message(AudioOutput* instance, AudioOutputMessage* message) {
    message->lock = api_lock_alloc_locked();

    furi_check(
        furi_message_queue_put(instance->message_queue, message, FuriWaitForever) == FuriStatusOk);

    api_lock_wait_unlock_and_free(message->lock);
}

AudioOutput* audio_output_alloc(
    AudioDecoder* decoder,
    float volume,
    AudioOutputFinishedCallback callback,
    void* context) {
    furi_check(decoder);
    furi_check(volume >= AUDIO_OUTPUT_VOLUME_MIN && volume <= AUDIO_OUTPUT_VOLUME_MAX);
    furi_check(callback);

    AudioOutput* instance = malloc(sizeof(AudioOutput));

    instance->message_queue =
        furi_message_queue_alloc(AUDIO_OUTPUT_MAX_MESSAGES, sizeof(AudioOutputMessage));
    instance->decoder = decoder;
    instance->callback = callback;
    instance->context = context;
    atomic_init(&instance->volume, volume);

    instance->thread = furi_thread_alloc_ex(
        AUDIO_OUTPUT_THREAD_NAME, AUDIO_OUTPUT_STACK_SIZE, audio_output_thread_callback, instance);
    // Each half of the DMA buffer must be refilled before the SAI has played the other one
    furi_thread_set_priority(instance->thread, FuriThreadPriorityHigh);
    furi_thread_start(instance->thread);

    return instance;
}

void audio_output_free(AudioOutput* instance) {
    furi_check(instance);

    AudioOutputMessage message = {.type = AudioOutputMessageTypeExit};
    audio_output_send_message(instance, &message);

    furi_thread_join(instance->thread);
    furi_thread_free(instance->thread);

    furi_message_queue_free(instance->message_queue);
    free(instance);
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
    furi_check(volume >= AUDIO_OUTPUT_VOLUME_MIN && volume <= AUDIO_OUTPUT_VOLUME_MAX);

    atomic_store_explicit(&instance->volume, volume, memory_order_relaxed);
}
