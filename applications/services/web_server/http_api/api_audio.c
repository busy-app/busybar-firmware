#include "http_api.h"
#include <toolbox/path.h>
#include <audio/audio.h>

#define TAG "HttpAudio"

#define AUDIO_ASSETS_DIR      EXT_PATH("user_assets")
#define FILE_NAME_LEN_MAX     32
#define AUDIO_STOP_TIMEOUT_MS 30000
/* Fallback: must be longer than the stream start timeout of the audio service */
#define AUDIO_PLAY_TIMEOUT_MS 9500

#define AUDIO_PLAY_BODY_FORMAT "{\"result\":\"OK\",\"playback_id\":%lu}\n"

typedef struct {
    int http_status;
    const char* code;
    const char* message;
} AudioErrorReply;

/* Response delayed until an audio event */
typedef struct {
    struct mg_connection* conn;
    FuriPubSubSubscription* audio_event_sub;
    struct mg_timer timeout_timer;
    AudioPlaybackId playback_id;
} AudioResponseContext;

static const AudioErrorReply audio_error_replies[] = {
    // The stream ended without an error before it started
    [AudioErrorNone] = {409, "stopped", "Stopped or replaced before it started"},
    [AudioErrorUrl] = {400, "url", "Invalid url"},
    [AudioErrorFile] = {404, "file", "Failed to open file"},
    [AudioErrorConnection] = {502, "connection", "Failed to connect to the server"},
    [AudioErrorRedirect] = {502, "redirect", "Redirects are not supported"},
    [AudioErrorHttpStatus] = {502, "http_status", "Server responded with an error"},
    [AudioErrorFormat] = {502, "format", "Invalid data or unsupported format"},
    [AudioErrorInterrupted] = {502, "interrupted", "Connection to the server was lost"},
    [AudioErrorTimeout] = {504, "timeout", "Stream has not started in time"},
    [AudioErrorBusy] = {409, "busy", "Something else is being played"},
};

static_assert(COUNT_OF(audio_error_replies) == AudioErrorMax);

static void audio_reply_error(
    struct mg_connection* conn,
    int http_status,
    AudioError error,
    const char* extra_headers) {
    const AudioErrorReply* reply = &audio_error_replies[error];
    FuriString* headers = furi_string_alloc_printf("%s%s", DEFAULT_JSON_HEADERS, extra_headers);

    mg_http_reply(
        conn,
        http_status,
        furi_string_get_cstr(headers),
        "{\"error\":\"%s\",\"error_code\":\"%s\"}\n",
        reply->message,
        reply->code);

    furi_string_free(headers);
}

static void audio_response_close_callback(struct mg_connection* conn) {
    furi_assert(conn);
    ConnectionContext* conn_ctx = (void*)conn->data;
    AudioResponseContext* ctx = conn_ctx->context;
    furi_assert(ctx);

    mg_timer_free(&web_srv_get_mgr()->timers, &ctx->timeout_timer);

    Audio* audio = furi_record_open(RECORD_AUDIO);
    furi_pubsub_unsubscribe(audio_get_pubsub(audio), ctx->audio_event_sub);
    furi_record_close(RECORD_AUDIO);

    conn_ctx->on_wakeup = NULL;
    conn_ctx->on_close = NULL;
    conn_ctx->context = NULL;
    free(ctx);
}

/* Call before the audio request to not miss any events */
static AudioResponseContext* audio_response_alloc(
    struct mg_connection* conn,
    FuriPubSubCallback event_callback,
    void (*wakeup_callback)(struct mg_connection* conn, void* data, size_t len)) {
    AudioResponseContext* ctx = malloc(sizeof(AudioResponseContext));
    ctx->conn = conn;

    ConnectionContext* conn_ctx = (void*)conn->data;
    conn_ctx->on_close = audio_response_close_callback;
    conn_ctx->on_wakeup = wakeup_callback;
    conn_ctx->context = ctx;

    Audio* audio = furi_record_open(RECORD_AUDIO);
    ctx->audio_event_sub = furi_pubsub_subscribe(audio_get_pubsub(audio), event_callback, ctx);
    furi_record_close(RECORD_AUDIO);

    return ctx;
}

static void audio_response_start_timeout(
    AudioResponseContext* ctx,
    uint32_t timeout_ms,
    void (*timeout_callback)(void* data)) {
    mg_timer_init(
        &web_srv_get_mgr()->timers,
        &ctx->timeout_timer,
        timeout_ms,
        MG_TIMER_ONCE,
        timeout_callback,
        ctx);
}

static void audio_stop_event_callback(const void* message, void* context) {
    AudioResponseContext* ctx = context;
    furi_assert(ctx);

    const AudioEvent* audio_event = (const AudioEvent*)message;
    furi_assert(audio_event);

    if(audio_event->type == AudioEventTypePlayEnd) {
        mg_wakeup(web_srv_get_mgr(), ctx->conn->id, NULL, 0);
    }
}

static void audio_stop_wakeup_callback(struct mg_connection* conn, void* data, size_t len) {
    UNUSED(data);
    UNUSED(len);
    furi_assert(conn);

    MG_REPLY_OK_CLOSE(conn);
    conn->is_draining = true;
}

static void audio_stop_timeout(void* data) {
    furi_assert(data);
    AudioResponseContext* ctx = data;

    MG_REPLY_ERROR_CLOSE(ctx->conn, 503, "Audio stop timeout");
    ctx->conn->is_draining = true;
}

static void audio_stop_handler(struct mg_connection* conn) {
    AudioResponseContext* ctx =
        audio_response_alloc(conn, audio_stop_event_callback, audio_stop_wakeup_callback);

    Audio* audio = furi_record_open(RECORD_AUDIO);
    const bool is_stopping = audio_stop(audio);
    furi_record_close(RECORD_AUDIO);

    if(is_stopping) {
        // Hold connection until AudioEventTypePlayEnd fires or timeout expires
        audio_response_start_timeout(ctx, AUDIO_STOP_TIMEOUT_MS, audio_stop_timeout);
    } else {
        audio_response_close_callback(conn);
        MG_REPLY_ERROR(conn, 410, "No audio is playing");
    }
}

/* The playback ID may be unknown yet: the web server thread matches the event */
static void audio_play_event_callback(const void* message, void* context) {
    AudioResponseContext* ctx = context;
    furi_assert(ctx);

    const AudioEvent* audio_event = message;
    furi_assert(audio_event);

    if(audio_event->type == AudioEventTypePlayStart ||
       audio_event->type == AudioEventTypePlayEnd) {
        mg_wakeup(web_srv_get_mgr(), ctx->conn->id, audio_event, sizeof(AudioEvent));
    }
}

static void audio_play_finish_response(struct mg_connection* conn) {
    ConnectionContext* conn_ctx = (void*)conn->data;
    // Ignore a PlayEnd event that is already pending
    conn_ctx->on_wakeup = NULL;
    conn->is_draining = true;
}

static void audio_play_wakeup_callback(struct mg_connection* conn, void* data, size_t len) {
    furi_assert(conn);
    ConnectionContext* conn_ctx = (void*)conn->data;
    AudioResponseContext* ctx = conn_ctx->context;
    furi_assert(ctx);

    AudioEvent event = {.type = AudioEventTypeMax};

    // A previous request on the same connection may have left an empty wakeup
    if(len == sizeof(event)) {
        memcpy(&event, data, sizeof(event));
    }

    if(event.type == AudioEventTypePlayStart && event.play_start.playback_id == ctx->playback_id) {
        mg_http_reply(
            conn,
            200,
            DEFAULT_JSON_HEADERS "Connection: close\r\n",
            AUDIO_PLAY_BODY_FORMAT,
            ctx->playback_id);
        audio_play_finish_response(conn);

    } else if(event.type == AudioEventTypePlayEnd && event.play_end.playback_id == ctx->playback_id) {
        const AudioError error = event.play_end.error;
        audio_reply_error(
            conn, audio_error_replies[error].http_status, error, "Connection: close\r\n");
        audio_play_finish_response(conn);
    }
}

static void audio_play_timeout(void* data) {
    furi_assert(data);
    AudioResponseContext* ctx = data;

    audio_reply_error(
        ctx->conn,
        audio_error_replies[AudioErrorTimeout].http_status,
        AudioErrorTimeout,
        "Connection: close\r\n");
    audio_play_finish_response(ctx->conn);
}

static void api_audio_status_handler(struct mg_connection* conn) {
    static const char* const state_names[] = {
        [AudioStateIdle] = "idle",
        [AudioStateConnecting] = "connecting",
        [AudioStatePlaying] = "playing",
    };

    static_assert(COUNT_OF(state_names) == AudioStateMax);

    Audio* audio = furi_record_open(RECORD_AUDIO);
    const AudioStatus status = audio_get_status(audio);
    furi_record_close(RECORD_AUDIO);

    if(status.state == AudioStateIdle) {
        MG_REPLY_OK_BODY(conn, "{\"state\":\"%s\"}\n", state_names[status.state]);
    } else {
        MG_REPLY_OK_BODY(
            conn,
            "{\"state\":\"%s\",\"playback_id\":%lu}\n",
            state_names[status.state],
            status.playback_id);
    }
}

static void api_audio_play_url(struct mg_connection* conn, const char* url) {
    AudioResponseContext* ctx =
        audio_response_alloc(conn, audio_play_event_callback, audio_play_wakeup_callback);

    Audio* audio = furi_record_open(RECORD_AUDIO);
    const AudioPlayResult result = audio_play_url(audio, url);
    furi_record_close(RECORD_AUDIO);

    if(result.error == AudioErrorNone) {
        // Hold connection until the stream has started or failed
        ctx->playback_id = result.playback_id;
        audio_response_start_timeout(ctx, AUDIO_PLAY_TIMEOUT_MS, audio_play_timeout);
    } else {
        audio_response_close_callback(conn);
        audio_reply_error(conn, audio_error_replies[result.error].http_status, result.error, "");
    }
}

static bool api_audio_play_handler(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx) {
    UNUSED(ctx);

    if(!IS_HTTP_ENDPOINT(path)) return false;

    if(method == HttpMethodGet) {
        api_audio_status_handler(conn);
        return true;
    }

    if(method == HttpMethodDelete) {
        audio_stop_handler(conn);
        return true;
    }

    FuriString* file_path = NULL;
    char* app_name = NULL;
    char* uploaded_path = NULL;
    char* stock_path = NULL;
    char* url = NULL;
    AudioPlayResult result = {.error = AudioErrorFile};

    do {
        app_name = mg_json_get_str(msg->body, "$.application_name");
        if(!app_name) {
            MG_REPLY_ERROR(conn, 400, "Missing application_name");
            break;
        }

        if(strnlen(app_name, APP_NAME_MAX_LENGTH + 1) > APP_NAME_MAX_LENGTH) {
            MG_REPLY_ERROR(conn, 400, "application_name is too long");
            break;
        }

        uploaded_path = mg_json_get_str(msg->body, "$.path");
        stock_path = mg_json_get_str(msg->body, "$.stock_path");
        url = mg_json_get_str(msg->body, "$.url");

        const size_t sources_count =
            (uploaded_path != NULL) + (stock_path != NULL) + (url != NULL);
        if(sources_count > 1) {
            MG_REPLY_ERROR(conn, 400, "Only one of path, stock_path and url can be defined");
            break;
        }
        if(sources_count == 0) {
            MG_REPLY_ERROR(conn, 400, "Missing path, stock_path or url");
            break;
        }

        if(url) {
            api_audio_play_url(conn, url);
            break;
        }

        if(uploaded_path) {
            file_path =
                furi_string_alloc_printf("%s/%s/%s", AUDIO_ASSETS_DIR, app_name, uploaded_path);
            if(!mg_path_is_sane(mg_str(furi_string_get_cstr(file_path)))) {
                MG_REPLY_ERROR(conn, 400, "Invalid path");
                break;
            }
        }

        if(stock_path) {
            char* file_name = NULL;
            for(char* c = stock_path; *c != 0; c++) {
                if(*c == '/') {
                    *c = '\0';
                    file_name = c + 1;
                }
            }
            if(!file_name || *file_name == '\0') {
                MG_REPLY_ERROR(conn, 400, "Wrong file name");
                break;
            }

            file_path = furi_string_alloc_printf(SHARED_SOUND_PATH("%s"), file_name);
        }

        Storage* storage = furi_record_open(RECORD_STORAGE);
        const bool file_exists = storage_file_exists(storage, furi_string_get_cstr(file_path));
        furi_record_close(RECORD_STORAGE);

        if(file_exists) {
            Audio* audio = furi_record_open(RECORD_AUDIO);
            result = audio_play_file(audio, furi_string_get_cstr(file_path));
            furi_record_close(RECORD_AUDIO);
        }

        if(result.error == AudioErrorNone) {
            MG_REPLY_OK_BODY(conn, AUDIO_PLAY_BODY_FORMAT, result.playback_id);
        } else {
            audio_reply_error(conn, 404, result.error, "");
        }
    } while(0);

    if(app_name) free(app_name);
    if(uploaded_path) free(uploaded_path);
    if(stock_path) free(stock_path);
    if(url) free(url);
    if(file_path) furi_string_free(file_path);

    return true;
}

static bool api_audio_volume_handler(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx) {
    UNUSED(msg);
    UNUSED(ctx);

    if(!IS_HTTP_ENDPOINT(path)) return false;

    if(method == HttpMethodGet) {
        Audio* audio = furi_record_open(RECORD_AUDIO);
        float volume = audio_get_volume(audio);
        furi_record_close(RECORD_AUDIO);

        FuriString* json_str =
            furi_string_alloc_printf("\"volume\":%lu", (uint32_t)roundf(volume * 100.f));

        MG_REPLY_OK_BODY(conn, "{%s}\n", furi_string_get_cstr(json_str));
        furi_string_free(json_str);
    } else if(method == HttpMethodPost) {
        bool success = false;
        do {
            if(msg->query.len == 0) break;

            char value_str[5];
            int volume = 0;
            bool silent = false;

            int value_len = mg_http_get_var(&msg->query, "volume", value_str, sizeof(value_str));
            if(value_len <= 0) break;
            bool value_present =
                mg_str_to_num(mg_str_n(value_str, value_len), 10, &volume, sizeof(volume));

            int silent_len = mg_http_get_var(&msg->query, "silent", value_str, sizeof(value_str));
            if(silent_len == 1) {
                if(value_str[0] == '1') {
                    silent = true;
                } else if(value_str[0] == '0') {
                    silent = false;
                } else {
                    break;
                }
            } else if(silent_len != -4) { /* -4 = var not present, see mg_http_get_var */
                break;
            }

            if(value_present) {
                if((volume > 100) || (volume < 0)) break;
                FURI_LOG_D(TAG, "HTTP Volume = %d", volume);
                Audio* audio = furi_record_open(RECORD_AUDIO);
                audio_set_volume(audio, (float)volume / 100.f);
                if(!silent) {
                    audio_play_notification(audio, SHARED_SOUND_PATH("volume_change.snd"));
                }
                furi_record_close(RECORD_AUDIO);
                success = true;
            }
        } while(0);

        if(success) {
            MG_REPLY_OK(conn);
        } else {
            MG_REPLY_BAD_REQUEST(conn);
        }
    }

    return true;
}

static const HttpHandler api_audio_handlers[] = {
    {
        .uri = "play",
        .method = HttpMethodGet | HttpMethodPost | HttpMethodDelete,
        .type = HttpHandlerCustom,
        .on_request = api_audio_play_handler,
    },
    {
        .uri = "volume",
        .method = HttpMethodGet | HttpMethodPost,
        .type = HttpHandlerCustom,
        .on_request = api_audio_volume_handler,
    },
};

typedef struct {
    HttpHandlersList_t handlers;
} ApiAudioCtx;

void* http_api_audio_alloc(void) {
    ApiAudioCtx* context = malloc(sizeof(ApiAudioCtx));
    HttpHandlersList_init(context->handlers);

    for(size_t i = COUNT_OF(api_audio_handlers); i > 0; i--) {
        http_handler_add(context->handlers, &api_audio_handlers[i - 1]);
    }
    return context;
}

void http_api_audio_free(void* ctx) {
    furi_assert(ctx);
    ApiAudioCtx* context = ctx;
    HttpHandlersList_clear(context->handlers);
    free(context);
}

bool http_api_audio_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx) {
    ApiAudioCtx* context = ctx;

    return http_handle_request(path, method, context->handlers, conn, msg);
}
