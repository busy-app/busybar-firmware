#include "audio_decoder.h"

#include <stdatomic.h>

#include <core/check.h>
#include <core/kernel.h>
#include <core/log.h>
#include <core/stream_buffer.h>

#define TAG "AudioDecoder"

/* 371 ms at 44100 Hz: covers the Storage delays seen while applications start (up to ~115 ms) */
#define AUDIO_DECODER_BUFFER_DEPTH (0x4000)
#define AUDIO_DECODER_CHUNK_DEPTH  (0x400)

#define AUDIO_DECODER_SAMPLE_SIZE (SIZEOF_MEMBER(AudioDecoder, chunk[0]))

struct AudioDecoder {
    FuriEventLoop* event_loop;
    FuriStreamBuffer* stream_buffer;
    size_t ready_size;

    AudioDecoderReadyCallback callback;
    void* context;

    atomic_bool is_finished;

    /* Owned by the writer thread */
    AudioFormat* format;
    int16_t chunk[AUDIO_DECODER_CHUNK_DEPTH];
    size_t chunk_offset;
    size_t chunk_count;
    bool is_end_of_file;
    bool is_ready_signaled;

    /* Owned by the reader thread */
    bool is_underrun;
};

bool audio_decoder_is_ready(AudioDecoder* instance) {
    furi_check(instance);

    return atomic_load_explicit(&instance->is_finished, memory_order_acquire) ||
           furi_stream_buffer_bytes_available(instance->stream_buffer) >= instance->ready_size;
}

static void audio_decoder_decode_chunk(AudioDecoder* instance) {
    const size_t samples_count =
        audio_format_read(instance->format, instance->chunk, COUNT_OF(instance->chunk));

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
 * the other events of the loop are processed in between. */
static void audio_decoder_stream_buffer_callback(FuriEventLoopObject* object, void* context) {
    furi_assert(context);
    AudioDecoder* instance = context;
    furi_assert(object == instance->stream_buffer);
    furi_assert(instance->format);

    if(instance->chunk_offset == instance->chunk_count && !instance->is_end_of_file) {
        audio_decoder_decode_chunk(instance);
    }

    audio_decoder_send_chunk(instance);

    if(instance->chunk_offset == instance->chunk_count && instance->is_end_of_file) {
        atomic_store_explicit(&instance->is_finished, true, memory_order_release);
        furi_event_loop_unsubscribe(instance->event_loop, instance->stream_buffer);
    }

    // The callback may stop the decoder, so the instance state must not be used after it
    if(!instance->is_ready_signaled && audio_decoder_is_ready(instance)) {
        instance->is_ready_signaled = true;
        instance->callback(instance->context);
    }
}

AudioDecoder* audio_decoder_alloc(
    FuriEventLoop* event_loop,
    size_t ready_samples_count,
    AudioDecoderReadyCallback callback,
    void* context) {
    furi_check(event_loop);
    furi_check(ready_samples_count > 0 && ready_samples_count <= AUDIO_DECODER_BUFFER_DEPTH);
    furi_check(callback);

    AudioDecoder* instance = malloc(sizeof(AudioDecoder));

    instance->event_loop = event_loop;
    instance->stream_buffer = furi_stream_buffer_alloc(
        AUDIO_DECODER_BUFFER_DEPTH * AUDIO_DECODER_SAMPLE_SIZE, AUDIO_DECODER_SAMPLE_SIZE);
    instance->ready_size = ready_samples_count * AUDIO_DECODER_SAMPLE_SIZE;
    instance->callback = callback;
    instance->context = context;

    return instance;
}

static void audio_decoder_reset(AudioDecoder* instance) {
    furi_stream_buffer_reset(instance->stream_buffer);
    instance->is_underrun = false;
    atomic_store_explicit(&instance->is_finished, false, memory_order_release);
}

void audio_decoder_start(AudioDecoder* instance, AudioFormat* format) {
    furi_check(instance);
    furi_check(format);
    furi_check(!instance->format);

    audio_decoder_reset(instance);

    instance->format = format;
    instance->chunk_offset = 0;
    instance->chunk_count = 0;
    instance->is_end_of_file = false;
    instance->is_ready_signaled = false;

    furi_event_loop_subscribe_stream_buffer(
        instance->event_loop,
        instance->stream_buffer,
        FuriEventLoopEventOut,
        audio_decoder_stream_buffer_callback,
        instance);
}

void audio_decoder_stop(AudioDecoder* instance) {
    furi_check(instance);

    furi_event_loop_maybe_unsubscribe(instance->event_loop, instance->stream_buffer);
    instance->format = NULL;
}

void audio_decoder_start_external(AudioDecoder* instance) {
    furi_check(instance);
    furi_check(!instance->format);

    audio_decoder_reset(instance);
}

size_t audio_decoder_write_external(
    AudioDecoder* instance,
    const int16_t* samples,
    size_t samples_count,
    uint32_t timeout_ms) {
    furi_check(instance);
    furi_check(samples);

    // The free space is a whole number of samples, see audio_decoder_send_chunk()
    const size_t sent_size = furi_stream_buffer_send(
        instance->stream_buffer,
        samples,
        samples_count * AUDIO_DECODER_SAMPLE_SIZE,
        furi_ms_to_ticks(timeout_ms));
    furi_check(sent_size % AUDIO_DECODER_SAMPLE_SIZE == 0);

    return sent_size / AUDIO_DECODER_SAMPLE_SIZE;
}

void audio_decoder_finish_external(AudioDecoder* instance) {
    furi_check(instance);

    atomic_store_explicit(&instance->is_finished, true, memory_order_release);
}

AudioDecoderReadResult
    audio_decoder_read(AudioDecoder* instance, int16_t* samples, size_t samples_count) {
    furi_check(instance);
    furi_check(samples);

    // The decoder sets the flag (release) only after its last send: reading it first (acquire)
    // guarantees the receive below sees every sample, so a short read then means the end of file.
    const bool is_finished = atomic_load_explicit(&instance->is_finished, memory_order_acquire);

    if(instance->is_underrun && audio_decoder_is_ready(instance)) {
        instance->is_underrun = false;
    }

    size_t read_size = 0;

    if(!instance->is_underrun) {
        read_size = furi_stream_buffer_receive(
            instance->stream_buffer, samples, samples_count * AUDIO_DECODER_SAMPLE_SIZE, 0);
        furi_check(read_size % AUDIO_DECODER_SAMPLE_SIZE == 0);
    }

    const size_t read_count = read_size / AUDIO_DECODER_SAMPLE_SIZE;
    AudioDecoderReadStatus status = AudioDecoderReadStatusOk;

    if(read_count < samples_count) {
        status = is_finished ? AudioDecoderReadStatusEndOfFile : AudioDecoderReadStatusUnderrun;
        instance->is_underrun = !is_finished;
    }

    return (AudioDecoderReadResult){
        .samples_count = read_count,
        .status = status,
    };
}
