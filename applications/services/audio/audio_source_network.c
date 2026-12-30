#include "audio_source_network.h"
#include "audio_source_i.h"

#include <stdatomic.h>

#include <furi.h>

#include <fetch/fetch.h>
#include <http/http_headers.h>
#include <http/http_response.h>

#define TAG "AudioSourceNetwork"

/* About 4 s of a 128 kbps stream */
#define AUDIO_SOURCE_NETWORK_BUFFER_SIZE  (64 * 1024UL)
#define AUDIO_SOURCE_NETWORK_REFILL_SIZE  (AUDIO_SOURCE_NETWORK_BUFFER_SIZE / 2)
#define AUDIO_SOURCE_NETWORK_DISCARD_SIZE (512)

/* Slow streams would take too long to reach the refill size */
#define AUDIO_SOURCE_NETWORK_REFILL_TIMEOUT_MS (2000UL)
#define AUDIO_SOURCE_NETWORK_REFILL_POLL_MS    (20UL)

/* How long it takes to notice an abort, a blocked transfer is woken up by the data otherwise */
#define AUDIO_SOURCE_NETWORK_TRANSFER_TIMEOUT_MS (50UL)

#define AUDIO_SOURCE_NETWORK_HTTP_STATUS_OK    (200)
#define AUDIO_SOURCE_NETWORK_HTTP_REDIRECT_MIN (300)
#define AUDIO_SOURCE_NETWORK_HTTP_REDIRECT_MAX (399)

#define AUDIO_SOURCE_NETWORK_HEADER_CONTENT_TYPE   "Content-Type"
#define AUDIO_SOURCE_NETWORK_HEADER_CONTENT_LENGTH "Content-Length"
#define AUDIO_SOURCE_NETWORK_HEADER_LIVE_PREFIX    "icy-"

typedef enum {
    AudioSourceNetworkFlagHeaders = 1UL << 0, /**< Response headers have been parsed */
    AudioSourceNetworkFlagClosed = 1UL << 1, /**< No more data will be received */
    AudioSourceNetworkFlagAborted = 1UL << 2, /**< Set once, never cleared */
} AudioSourceNetworkFlag;

typedef struct {
    uint32_t http_status;
    FuriString* content_type;
    uint64_t content_length;
    bool has_content_length;
    bool is_live;
} AudioSourceNetworkResponse;

struct AudioSourceNetwork {
    AudioSource base;
    FuriStreamBuffer* stream_buffer;
    FuriEventFlag* flags;

    Fetch* fetch;
    FetchHandle* handle;
    FetchRequest request;

    atomic_bool is_disconnecting; /**< The received data is dropped */
    atomic_bool has_failed;
    bool is_refilling;

    /* Valid once AudioSourceNetworkFlagHeaders is set */
    AudioSourceNetworkResponse response;
};

static bool audio_source_network_is_flag_set(const AudioSourceNetwork* instance, uint32_t flag) {
    return (furi_event_flag_get(instance->flags) & flag) != 0;
}

static void
    audio_source_network_parse_headers(AudioSourceNetwork* instance, const StringSlice* data) {
    HttpHeaders* headers = http_headers_alloc();

    if(!http_headers_parse(headers, data->first_char, data->length)) {
        FURI_LOG_W(TAG, "Malformed headers");
    }

    const HttpHeader* content_type =
        http_headers_get(headers, AUDIO_SOURCE_NETWORK_HEADER_CONTENT_TYPE);

    if(content_type) {
        furi_string_set(instance->response.content_type, content_type->value);
    }

    const HttpHeader* content_length =
        http_headers_get(headers, AUDIO_SOURCE_NETWORK_HEADER_CONTENT_LENGTH);

    // Fetch has already rejected the response if the value is not a number
    if(content_length) {
        instance->response.content_length =
            strtoull(furi_string_get_cstr(content_length->value), NULL, 10);
        instance->response.has_content_length = true;
    }

    for(size_t i = 0; i < http_headers_get_count(headers); ++i) {
        const char* key = furi_string_get_cstr(http_headers_get_by_index(headers, i)->key);

        if(strncasecmp(
               key,
               AUDIO_SOURCE_NETWORK_HEADER_LIVE_PREFIX,
               strlen(AUDIO_SOURCE_NETWORK_HEADER_LIVE_PREFIX)) == 0) {
            instance->response.is_live = true;
            break;
        }
    }

    http_headers_free(headers);
}

static void
    audio_source_network_header_callback(const void* data, size_t data_size, void* context) {
    furi_assert(context);
    AudioSourceNetwork* instance = context;

    HttpResponse response;
    http_response_init(&response);

    if(http_response_parse(&response, data, data_size)) {
        audio_source_network_parse_headers(instance, &response.headers);
    } else {
        FURI_LOG_W(TAG, "Malformed response");
    }

    instance->response.http_status = response.status;

    furi_event_flag_set(instance->flags, AudioSourceNetworkFlagHeaders);
}

/* Blocks while the buffer is full. The Fetch instance has no other requests to serve. */
static void
    audio_source_network_rx_data_callback(const void* data, size_t data_size, void* context) {
    furi_assert(context);
    AudioSourceNetwork* instance = context;

    const uint8_t* bytes = data;
    size_t sent_size = 0;

    while(sent_size < data_size && !atomic_load(&instance->is_disconnecting)) {
        sent_size += furi_stream_buffer_send(
            instance->stream_buffer,
            &bytes[sent_size],
            data_size - sent_size,
            furi_ms_to_ticks(AUDIO_SOURCE_NETWORK_TRANSFER_TIMEOUT_MS));
    }
}

static void audio_source_network_error_callback(const char* error, void* context) {
    furi_assert(context);
    AudioSourceNetwork* instance = context;

    FURI_LOG_E(TAG, "%s", error);
    atomic_store(&instance->has_failed, true);
}

static void
    audio_source_network_done_callback(FetchHandle* handle, FetchStatus status, void* context) {
    UNUSED(handle);
    UNUSED(status);
    furi_assert(context);
    AudioSourceNetwork* instance = context;

    furi_event_flag_set(instance->flags, AudioSourceNetworkFlagClosed);
}

/* Returns at the end of the data, on abort, or when there is something to read after the wait. */
static void audio_source_network_wait_refill(AudioSourceNetwork* instance) {
    const uint32_t start_tick = furi_get_tick();
    const uint32_t timeout_ticks = furi_ms_to_ticks(AUDIO_SOURCE_NETWORK_REFILL_TIMEOUT_MS);

    while(true) {
        const size_t available_size = furi_stream_buffer_bytes_available(instance->stream_buffer);
        const bool is_timeout = furi_get_tick() - start_tick >= timeout_ticks;

        if(available_size >= AUDIO_SOURCE_NETWORK_REFILL_SIZE ||
           (is_timeout && available_size > 0)) {
            break;
        }

        const uint32_t flags = furi_event_flag_wait(
            instance->flags,
            AudioSourceNetworkFlagClosed | AudioSourceNetworkFlagAborted,
            FuriFlagWaitAny | FuriFlagNoClear,
            furi_ms_to_ticks(AUDIO_SOURCE_NETWORK_REFILL_POLL_MS));

        if((flags & FuriFlagError) == 0) {
            break;
        }
    }
}

/* Returns 0 only at the end of the data or on abort. */
static size_t
    audio_source_network_receive(AudioSourceNetwork* instance, void* data, size_t data_size) {
    size_t received_size = 0;

    while(received_size == 0 &&
          !audio_source_network_is_flag_set(instance, AudioSourceNetworkFlagAborted)) {
        if(instance->is_refilling) {
            audio_source_network_wait_refill(instance);
            instance->is_refilling = false;
        }

        // Checked before the buffer: the flag is set after the last portion of data was sent
        const bool is_closed =
            audio_source_network_is_flag_set(instance, AudioSourceNetworkFlagClosed);

        received_size = furi_stream_buffer_receive(instance->stream_buffer, data, data_size, 0);

        if(received_size == 0) {
            if(is_closed) {
                break;
            }

            instance->is_refilling = true;
        }
    }

    return received_size;
}

static void audio_source_network_free_callback(AudioSource* base) {
    audio_source_network_free((AudioSourceNetwork*)base);
}

static size_t audio_source_network_read_callback(AudioSource* base, void* data, size_t data_size) {
    AudioSourceNetwork* instance = (AudioSourceNetwork*)base;
    furi_check(instance->handle);

    uint8_t* bytes = data;
    size_t total_size = 0;

    while(total_size < data_size) {
        const size_t received_size =
            audio_source_network_receive(instance, &bytes[total_size], data_size - total_size);

        if(received_size == 0) {
            break;
        }

        total_size += received_size;
    }

    return total_size;
}

static bool audio_source_network_skip_callback(AudioSource* base, size_t data_size) {
    uint8_t discarded[AUDIO_SOURCE_NETWORK_DISCARD_SIZE];
    size_t remaining_size = data_size;

    while(remaining_size > 0) {
        const size_t portion_size = MIN(remaining_size, sizeof(discarded));

        if(audio_source_network_read_callback(base, discarded, portion_size) != portion_size) {
            break;
        }

        remaining_size -= portion_size;
    }

    return remaining_size == 0;
}

static bool audio_source_network_get_size_callback(AudioSource* base, uint64_t* size) {
    const AudioSourceNetwork* instance = (AudioSourceNetwork*)base;

    if(instance->response.has_content_length) {
        *size = instance->response.content_length;
    }

    return instance->response.has_content_length;
}

static const AudioSourceInterface audio_source_network_interface = {
    .free = audio_source_network_free_callback,
    .read = audio_source_network_read_callback,
    .skip = audio_source_network_skip_callback,
    .get_size = audio_source_network_get_size_callback,
};

AudioSourceNetwork* audio_source_network_alloc(const char* url) {
    furi_check(url);

    AudioSourceNetwork* instance = malloc(sizeof(AudioSourceNetwork));

    instance->base.interface = &audio_source_network_interface;
    instance->stream_buffer = furi_stream_buffer_alloc(AUDIO_SOURCE_NETWORK_BUFFER_SIZE, 1);
    instance->flags = furi_event_flag_alloc();
    instance->response.content_type = furi_string_alloc();
    instance->request.url = url;

    return instance;
}

void audio_source_network_free(AudioSourceNetwork* instance) {
    furi_check(instance);

    audio_source_network_disconnect(instance);

    furi_string_free(instance->response.content_type);
    furi_event_flag_free(instance->flags);
    furi_stream_buffer_free(instance->stream_buffer);
    free(instance);
}

static void audio_source_network_reset(AudioSourceNetwork* instance) {
    furi_event_flag_clear(
        instance->flags, AudioSourceNetworkFlagHeaders | AudioSourceNetworkFlagClosed);
    furi_stream_buffer_reset(instance->stream_buffer);
    furi_string_reset(instance->response.content_type);
    instance->response = (AudioSourceNetworkResponse){
        .content_type = instance->response.content_type,
    };

    atomic_store(&instance->is_disconnecting, false);
    atomic_store(&instance->has_failed, false);

    instance->is_refilling = true;
}

static AudioSourceNetworkStatus
    audio_source_network_get_response_status(const AudioSourceNetwork* instance) {
    AudioSourceNetworkStatus status;

    if(audio_source_network_is_flag_set(instance, AudioSourceNetworkFlagAborted)) {
        status = AudioSourceNetworkStatusAborted;

    } else if(!audio_source_network_is_flag_set(instance, AudioSourceNetworkFlagHeaders)) {
        status = AudioSourceNetworkStatusConnectionFailed;

    } else if(instance->response.http_status == AUDIO_SOURCE_NETWORK_HTTP_STATUS_OK) {
        status = AudioSourceNetworkStatusOk;

    } else if(
        instance->response.http_status >= AUDIO_SOURCE_NETWORK_HTTP_REDIRECT_MIN &&
        instance->response.http_status <= AUDIO_SOURCE_NETWORK_HTTP_REDIRECT_MAX) {
        FURI_LOG_E(TAG, "Redirects are not supported (HTTP %lu)", instance->response.http_status);
        status = AudioSourceNetworkStatusRedirected;

    } else {
        FURI_LOG_E(TAG, "Unexpected response: HTTP %lu", instance->response.http_status);
        status = AudioSourceNetworkStatusRejected;
    }

    return status;
}

AudioSourceNetworkStatus audio_source_network_connect(AudioSourceNetwork* instance) {
    furi_check(instance);
    furi_check(!instance->fetch);

    audio_source_network_reset(instance);

    const FetchCallbacks callbacks = {
        .rx_data_callback = audio_source_network_rx_data_callback,
        .header_callback = audio_source_network_header_callback,
        .error_callback = audio_source_network_error_callback,
        .done_callback = audio_source_network_done_callback,
        .callback_context = instance,
    };

    instance->fetch = fetch_alloc();
    instance->handle = fetch_init(instance->fetch, &instance->request, &callbacks);
    furi_check(instance->handle);
    fetch_start(instance->handle);

    furi_event_flag_wait(
        instance->flags,
        AudioSourceNetworkFlagHeaders | AudioSourceNetworkFlagClosed |
            AudioSourceNetworkFlagAborted,
        FuriFlagWaitAny | FuriFlagNoClear,
        FuriWaitForever);

    const AudioSourceNetworkStatus status = audio_source_network_get_response_status(instance);

    if(status != AudioSourceNetworkStatusOk) {
        audio_source_network_disconnect(instance);
    }

    return status;
}

void audio_source_network_disconnect(AudioSourceNetwork* instance) {
    furi_check(instance);

    if(instance->fetch) {
        atomic_store(&instance->is_disconnecting, true);

        fetch_stop(instance->handle);
        fetch_join(instance->handle, FuriWaitForever);
        instance->handle = NULL;

        fetch_free(instance->fetch);
        instance->fetch = NULL;
    }
}

void audio_source_network_abort(AudioSourceNetwork* instance) {
    furi_check(instance);

    furi_event_flag_set(instance->flags, AudioSourceNetworkFlagAborted);
}

AudioSource* audio_source_network_get_source(AudioSourceNetwork* instance) {
    furi_check(instance);

    return &instance->base;
}

const char* audio_source_network_get_content_type(const AudioSourceNetwork* instance) {
    furi_check(instance);

    return furi_string_get_cstr(instance->response.content_type);
}

bool audio_source_network_is_live(const AudioSourceNetwork* instance) {
    furi_check(instance);

    return instance->response.is_live;
}

bool audio_source_network_has_failed(const AudioSourceNetwork* instance) {
    furi_check(instance);

    return atomic_load(&instance->has_failed);
}
