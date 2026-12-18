#include "audio_decoder.h"

#include <furi.h>
#include <stdatomic.h>

#include <toolbox/api_lock.h>

#define TAG "AudioDecoder"

#define AUDIO_DECODER_THREAD_NAME "AudioDecoder"
/* minimp3 keeps its ~16 KiB scratch area on the stack */
#define AUDIO_DECODER_STACK_SIZE  (20 * 1024UL)

#define AUDIO_DECODER_MAX_MESSAGES (4)

/* 371 ms at 44100 Hz: covers the Storage delays seen while applications start (up to ~115 ms) */
#define AUDIO_DECODER_BUFFER_DEPTH (0x4000)
#define AUDIO_DECODER_CHUNK_DEPTH  (0x400)

#define AUDIO_DECODER_SAMPLE_SIZE (sizeof(int16_t))

typedef enum {
    AudioDecoderMessageTypeStart,
    AudioDecoderMessageTypeStop,
    AudioDecoderMessageTypeExit,
    AudioDecoderMessageTypeMax,
} AudioDecoderMessageType;

typedef struct {
    AudioFile* file;
} AudioDecoderMessageStart;

typedef struct {
    AudioDecoderMessageType type;
    FuriApiLock lock;
    union {
        AudioDecoderMessageStart start;
    };
} AudioDecoderMessage;

struct AudioDecoder {
    FuriThread* thread;
    FuriMessageQueue* message_queue;
    FuriStreamBuffer* stream_buffer;
    size_t ready_size;

    AudioDecoderReadyCallback callback;
    void* context;

    atomic_bool is_finished;

    /* Owned by the decoder thread */
    FuriEventLoop* event_loop;
    AudioFile* file;
    int16_t chunk[AUDIO_DECODER_CHUNK_DEPTH];
    size_t chunk_offset;
    size_t chunk_count;
    bool is_end_of_file;
    bool is_ready_signaled;
};

typedef void (*AudioDecoderMessageHandler)(AudioDecoder* instance, AudioDecoderMessage* message);

static bool audio_decoder_is_ready_internal(AudioDecoder* instance) {
    return atomic_load_explicit(&instance->is_finished, memory_order_acquire) ||
           furi_stream_buffer_bytes_available(instance->stream_buffer) >= instance->ready_size;
}

static void audio_decoder_decode_chunk(AudioDecoder* instance) {
    const size_t samples_count =
        audio_file_read(instance->file, instance->chunk, COUNT_OF(instance->chunk));

    instance->chunk_offset = 0;
    instance->chunk_count = samples_count;
    instance->is_end_of_file = samples_count < COUNT_OF(instance->chunk);
}

/* The reader takes whole samples only, so the free space is always a whole number of samples */
static void audio_decoder_send_chunk(AudioDecoder* instance) {
    const size_t free_count =
        furi_stream_buffer_spaces_available(instance->stream_buffer) / AUDIO_DECODER_SAMPLE_SIZE;
    const size_t send_count = MIN(free_count, instance->chunk_count - instance->chunk_offset);
    const size_t send_size = send_count * AUDIO_DECODER_SAMPLE_SIZE;

    const size_t sent_size = furi_stream_buffer_send(
        instance->stream_buffer, &instance->chunk[instance->chunk_offset], send_size, 0);
    furi_assert(sent_size == send_size);

    instance->chunk_offset += sent_size / AUDIO_DECODER_SAMPLE_SIZE;
}

/* Level-triggered: called while the buffer has free space, one chunk at a time, so that
 * messages are processed in between. */
static void audio_decoder_stream_buffer_callback(FuriEventLoopObject* object, void* context) {
    furi_assert(context);
    AudioDecoder* instance = context;
    furi_assert(object == instance->stream_buffer);
    furi_assert(instance->file);

    if(instance->chunk_offset == instance->chunk_count && !instance->is_end_of_file) {
        audio_decoder_decode_chunk(instance);
    }

    audio_decoder_send_chunk(instance);

    if(instance->chunk_offset == instance->chunk_count && instance->is_end_of_file) {
        atomic_store_explicit(&instance->is_finished, true, memory_order_release);
        furi_event_loop_unsubscribe(instance->event_loop, instance->stream_buffer);
    }

    if(!instance->is_ready_signaled && audio_decoder_is_ready_internal(instance)) {
        instance->is_ready_signaled = true;
        instance->callback(instance->context);
    }
}

static void
    audio_decoder_start_message_handler(AudioDecoder* instance, AudioDecoderMessage* message) {
    furi_assert(!instance->file);

    furi_stream_buffer_reset(instance->stream_buffer);

    instance->file = message->start.file;
    instance->chunk_offset = 0;
    instance->chunk_count = 0;
    instance->is_end_of_file = false;
    instance->is_ready_signaled = false;
    atomic_store_explicit(&instance->is_finished, false, memory_order_release);

    furi_event_loop_subscribe_stream_buffer(
        instance->event_loop,
        instance->stream_buffer,
        FuriEventLoopEventOut,
        audio_decoder_stream_buffer_callback,
        instance);
}

static void
    audio_decoder_stop_message_handler(AudioDecoder* instance, AudioDecoderMessage* message) {
    UNUSED(message);

    furi_event_loop_maybe_unsubscribe(instance->event_loop, instance->stream_buffer);
    instance->file = NULL;
}

static void
    audio_decoder_exit_message_handler(AudioDecoder* instance, AudioDecoderMessage* message) {
    UNUSED(message);
    furi_assert(!instance->file);

    furi_event_loop_stop(instance->event_loop);
}

static const AudioDecoderMessageHandler audio_decoder_message_handlers[] = {
    [AudioDecoderMessageTypeStart] = audio_decoder_start_message_handler,
    [AudioDecoderMessageTypeStop] = audio_decoder_stop_message_handler,
    [AudioDecoderMessageTypeExit] = audio_decoder_exit_message_handler,
};

static_assert(COUNT_OF(audio_decoder_message_handlers) == AudioDecoderMessageTypeMax);

static void audio_decoder_message_queue_callback(FuriEventLoopObject* object, void* context) {
    furi_assert(context);
    AudioDecoder* instance = context;
    furi_assert(object == instance->message_queue);

    AudioDecoderMessage message;
    while(furi_message_queue_get(instance->message_queue, &message, 0) == FuriStatusOk) {
        furi_check(message.type < AudioDecoderMessageTypeMax);
        audio_decoder_message_handlers[message.type](instance, &message);
        api_lock_unlock(message.lock);
    }
}

static int32_t audio_decoder_thread_callback(void* context) {
    furi_assert(context);
    AudioDecoder* instance = context;

    instance->event_loop = furi_event_loop_alloc();

    furi_event_loop_subscribe_message_queue(
        instance->event_loop,
        instance->message_queue,
        FuriEventLoopEventIn,
        audio_decoder_message_queue_callback,
        instance);

    furi_event_loop_run(instance->event_loop);

    furi_event_loop_unsubscribe(instance->event_loop, instance->message_queue);
    furi_event_loop_free(instance->event_loop);

    return 0;
}

static void audio_decoder_send_message(AudioDecoder* instance, AudioDecoderMessage* message) {
    message->lock = api_lock_alloc_locked();

    furi_check(
        furi_message_queue_put(instance->message_queue, message, FuriWaitForever) == FuriStatusOk);

    api_lock_wait_unlock_and_free(message->lock);
}

AudioDecoder* audio_decoder_alloc(
    size_t ready_samples_count,
    AudioDecoderReadyCallback callback,
    void* context) {
    furi_check(ready_samples_count > 0 && ready_samples_count <= AUDIO_DECODER_BUFFER_DEPTH);
    furi_check(callback);

    AudioDecoder* instance = malloc(sizeof(AudioDecoder));

    instance->message_queue =
        furi_message_queue_alloc(AUDIO_DECODER_MAX_MESSAGES, sizeof(AudioDecoderMessage));
    instance->stream_buffer = furi_stream_buffer_alloc(
        AUDIO_DECODER_BUFFER_DEPTH * AUDIO_DECODER_SAMPLE_SIZE, AUDIO_DECODER_SAMPLE_SIZE);
    instance->ready_size = ready_samples_count * AUDIO_DECODER_SAMPLE_SIZE;
    instance->callback = callback;
    instance->context = context;

    instance->thread = furi_thread_alloc_ex(
        AUDIO_DECODER_THREAD_NAME,
        AUDIO_DECODER_STACK_SIZE,
        audio_decoder_thread_callback,
        instance);
    // The buffer runs ahead of playback, so decoding does not need to preempt other threads
    furi_thread_set_priority(instance->thread, FuriThreadPriorityNormal);
    furi_thread_start(instance->thread);

    return instance;
}

void audio_decoder_free(AudioDecoder* instance) {
    furi_check(instance);

    AudioDecoderMessage message = {.type = AudioDecoderMessageTypeExit};
    audio_decoder_send_message(instance, &message);

    furi_thread_join(instance->thread);
    furi_thread_free(instance->thread);

    furi_stream_buffer_free(instance->stream_buffer);
    furi_message_queue_free(instance->message_queue);
    free(instance);
}

void audio_decoder_start(AudioDecoder* instance, AudioFile* file) {
    furi_check(instance);
    furi_check(file);

    AudioDecoderMessage message = {
        .type = AudioDecoderMessageTypeStart,
        .start.file = file,
    };

    audio_decoder_send_message(instance, &message);
}

void audio_decoder_stop(AudioDecoder* instance) {
    furi_check(instance);

    AudioDecoderMessage message = {.type = AudioDecoderMessageTypeStop};
    audio_decoder_send_message(instance, &message);
}

bool audio_decoder_is_ready(AudioDecoder* instance) {
    furi_check(instance);

    return audio_decoder_is_ready_internal(instance);
}

AudioDecoderReadResult
    audio_decoder_read(AudioDecoder* instance, int16_t* samples, size_t samples_count) {
    furi_check(instance);
    furi_check(samples);

    // The decoder sets the flag (release) only after its last send: reading it first (acquire)
    // guarantees the receive below sees every sample, so a short read then means the end of file.
    const bool is_finished = atomic_load_explicit(&instance->is_finished, memory_order_acquire);

    const size_t read_size = furi_stream_buffer_receive(
        instance->stream_buffer, samples, samples_count * AUDIO_DECODER_SAMPLE_SIZE, 0);
    furi_check(read_size % AUDIO_DECODER_SAMPLE_SIZE == 0);

    const size_t read_count = read_size / AUDIO_DECODER_SAMPLE_SIZE;
    AudioDecoderReadStatus status = AudioDecoderReadStatusOk;

    if(read_count < samples_count) {
        status = is_finished ? AudioDecoderReadStatusEndOfFile : AudioDecoderReadStatusUnderrun;
    }

    return (AudioDecoderReadResult){
        .samples_count = read_count,
        .status = status,
    };
}
