#include "audio_stream.h"
#include "audio_source_network.h"

#include <stdatomic.h>

#include <furi.h>

#include <toolbox/url.h>

#define TAG "AudioStream"

/* Same as AudioSrv: the MP3 decoder needs most of it */
#define AUDIO_STREAM_STACK_SIZE (20 * 1024UL)

#define AUDIO_STREAM_CHUNK_DEPTH      (0x400)
#define AUDIO_STREAM_WRITE_TIMEOUT_MS (50UL)

#define AUDIO_STREAM_RECONNECT_DELAY_MIN_MS (1000UL)
#define AUDIO_STREAM_RECONNECT_DELAY_MAX_MS (30000UL)
#define AUDIO_STREAM_RECONNECT_MAX_COUNT    (10)

/* A connection that lasted for this long starts the count of failures over */
#define AUDIO_STREAM_STABLE_SAMPLES (30UL * AUDIO_FORMAT_SAMPLE_RATE)

typedef enum {
    AudioStreamFlagAborted = 1UL << 0,
} AudioStreamFlag;

struct AudioStream {
    FuriThread* thread;
    FuriEventFlag* flags;
    AudioSourceNetwork* source;
    AudioDecoder* decoder;
    char* url;
    char* url_path;

    AudioStreamEventCallback callback;
    void* context;

    _Atomic AudioStreamState state;
    _Atomic AudioStreamError error;

    /* Owned by the stream thread */
    int16_t chunk[AUDIO_STREAM_CHUNK_DEPTH];
    bool is_ready_signaled;
    bool is_live;
    uint32_t failures_count;
};

static const AudioStreamError audio_stream_connection_errors[] = {
    [AudioSourceNetworkStatusOk] = AudioStreamErrorNone,
    [AudioSourceNetworkStatusAborted] = AudioStreamErrorNone,
    [AudioSourceNetworkStatusConnectionFailed] = AudioStreamErrorConnection,
    [AudioSourceNetworkStatusRedirected] = AudioStreamErrorRedirect,
    [AudioSourceNetworkStatusRejected] = AudioStreamErrorHttpStatus,
};

static_assert(COUNT_OF(audio_stream_connection_errors) == AudioSourceNetworkStatusMax);

static bool audio_stream_is_aborted(const AudioStream* instance) {
    return (furi_event_flag_get(instance->flags) & AudioStreamFlagAborted) != 0;
}

static void audio_stream_set_state(AudioStream* instance, AudioStreamState state) {
    atomic_store(&instance->state, state);
    instance->callback(AudioStreamEventStateChanged, instance->context);
}

static void audio_stream_signal_ready(AudioStream* instance) {
    if(!instance->is_ready_signaled && audio_decoder_is_ready(instance->decoder)) {
        instance->is_ready_signaled = true;
        instance->callback(AudioStreamEventReady, instance->context);
    }
}

static void audio_stream_write_chunk(AudioStream* instance, size_t samples_count) {
    size_t written_count = 0;

    while(written_count < samples_count && !audio_stream_is_aborted(instance)) {
        written_count += audio_decoder_write_external(
            instance->decoder,
            &instance->chunk[written_count],
            samples_count - written_count,
            AUDIO_STREAM_WRITE_TIMEOUT_MS);

        audio_stream_signal_ready(instance);
    }
}

static void audio_stream_decode(AudioStream* instance, AudioFile* file) {
    uint64_t total_count = 0;
    size_t samples_count;

    do {
        samples_count = audio_file_read(file, instance->chunk, COUNT_OF(instance->chunk));
        audio_stream_write_chunk(instance, samples_count);
        total_count += samples_count;
    } while(samples_count == COUNT_OF(instance->chunk) && !audio_stream_is_aborted(instance));

    if(total_count >= AUDIO_STREAM_STABLE_SAMPLES) {
        instance->failures_count = 0;
    }
}

static AudioStreamError audio_stream_play_connected(AudioStream* instance) {
    AudioStreamError error = AudioStreamErrorFormat;

    const char* content_type = audio_source_network_get_content_type(instance->source);
    const AudioFormatInterface* interface =
        audio_format_find_for_stream(content_type, instance->url_path);

    if(interface) {
        AudioFile* file =
            audio_file_open_source(audio_source_network_get_source(instance->source), interface);

        if(file) {
            instance->is_live = audio_source_network_is_live(instance->source);
            audio_stream_decode(instance, file);
            audio_file_close(file);
            error = AudioStreamErrorNone;
        }
    } else {
        FURI_LOG_E(TAG, "Unsupported content type: '%s'", content_type);
    }

    uint64_t size;

    // Any failure to read looks like the end of the data to the format decoders
    if(audio_source_network_has_failed(instance->source)) {
        error = AudioStreamErrorInterrupted;

    } else if(
        error == AudioStreamErrorNone &&
        audio_source_get_size(audio_source_network_get_source(instance->source), &size)) {
        // Some servers send the headers of a live stream with ordinary files, too
        instance->is_live = false;
    }

    return error;
}

static AudioStreamError audio_stream_play_once(AudioStream* instance) {
    const AudioSourceNetworkStatus status = audio_source_network_connect(instance->source);
    AudioStreamError error = audio_stream_connection_errors[status];

    if(status == AudioSourceNetworkStatusOk) {
        audio_stream_set_state(instance, AudioStreamStateReceiving);
        error = audio_stream_play_connected(instance);
        audio_source_network_disconnect(instance->source);
    }

    return error;
}

static void audio_stream_wait_reconnect(AudioStream* instance) {
    const uint32_t delay_ms =
        MIN(AUDIO_STREAM_RECONNECT_DELAY_MIN_MS << (instance->failures_count - 1),
            AUDIO_STREAM_RECONNECT_DELAY_MAX_MS);

    audio_stream_set_state(instance, AudioStreamStateConnecting);

    FURI_LOG_W(TAG, "Interrupted, reconnecting in %lu ms", delay_ms);
    furi_event_flag_wait(
        instance->flags,
        AudioStreamFlagAborted,
        FuriFlagWaitAny | FuriFlagNoClear,
        furi_ms_to_ticks(delay_ms));
}

static int32_t audio_stream_thread_callback(void* context) {
    furi_assert(context);
    AudioStream* instance = context;

    AudioStreamError error;

    while(true) {
        error = audio_stream_play_once(instance);

        // A live stream never ends by itself, whatever the reason was
        if(!instance->is_live || audio_stream_is_aborted(instance) ||
           instance->failures_count == AUDIO_STREAM_RECONNECT_MAX_COUNT) {
            break;
        }

        instance->failures_count++;
        audio_stream_wait_reconnect(instance);
    }

    if(audio_stream_is_aborted(instance)) {
        error = AudioStreamErrorNone;
    } else if(instance->is_live && error == AudioStreamErrorNone) {
        // The server has closed the last connection properly, but the stream was not supposed to end
        error = AudioStreamErrorInterrupted;
    }

    if(error != AudioStreamErrorNone) {
        FURI_LOG_E(TAG, "Stream failed: %d", error);
    }

    atomic_store(&instance->error, error);

    audio_decoder_finish_external(instance->decoder);
    audio_stream_signal_ready(instance);
    instance->callback(AudioStreamEventFinished, instance->context);

    return 0;
}

static char* audio_stream_get_url_path(const char* url) {
    Url* parser = url_alloc();
    furi_check(url_parse(parser, url));
    char* path = string_slice_to_owned_cstr(url_get_part(parser, UrlPartIdPathname));
    url_free(parser);

    return path;
}

AudioStream* audio_stream_alloc(
    const char* url,
    AudioDecoder* decoder,
    AudioStreamEventCallback callback,
    void* context) {
    furi_check(url);
    furi_check(decoder);
    furi_check(callback);

    AudioStream* instance = malloc(sizeof(AudioStream));

    instance->flags = furi_event_flag_alloc();
    instance->url = strdup(url);
    instance->url_path = audio_stream_get_url_path(url);
    instance->source = audio_source_network_alloc(instance->url);
    instance->decoder = decoder;
    instance->callback = callback;
    instance->context = context;

    instance->thread =
        furi_thread_alloc_ex(TAG, AUDIO_STREAM_STACK_SIZE, audio_stream_thread_callback, instance);
    furi_thread_start(instance->thread);

    return instance;
}

void audio_stream_free(AudioStream* instance) {
    furi_check(instance);

    furi_thread_join(instance->thread);
    furi_thread_free(instance->thread);

    audio_source_network_free(instance->source);
    furi_event_flag_free(instance->flags);
    free(instance->url_path);
    free(instance->url);
    free(instance);
}

void audio_stream_abort(AudioStream* instance) {
    furi_check(instance);

    furi_event_flag_set(instance->flags, AudioStreamFlagAborted);
    audio_source_network_abort(instance->source);
}

AudioStreamState audio_stream_get_state(const AudioStream* instance) {
    furi_check(instance);

    return atomic_load(&instance->state);
}

AudioStreamError audio_stream_get_error(const AudioStream* instance) {
    furi_check(instance);

    return atomic_load(&instance->error);
}
