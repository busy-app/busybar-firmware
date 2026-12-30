#include "audio_i.h"

#include <toolbox/url.h>

#define AUDIO_URL_PREFIX_HTTP  "http://"
#define AUDIO_URL_PREFIX_HTTPS "https://"

static void audio_send_message(Audio* instance, const AudioMessage* message) {
    furi_check(
        furi_message_queue_put(instance->message_queue, message, FuriWaitForever) == FuriStatusOk);

    if(message->lock) {
        api_lock_wait_unlock_and_free(message->lock);
    }
}

AudioPlayResult audio_play_file(Audio* instance, const char* file_name) {
    furi_check(instance);
    furi_check(file_name);

    AudioPlayResult result;

    const AudioMessage msg = {
        .type = AudioMessageTypePlayFile,
        .lock = api_lock_alloc_locked(),
        .play_file =
            {
                .file_name = file_name,
                .out_result = &result,
            },
    };

    audio_send_message(instance, &msg);

    return result;
}

AudioPlayResult audio_play_notification(Audio* instance, const char* file_name) {
    furi_check(instance);
    furi_check(file_name);

    AudioPlayResult result;

    const AudioMessage msg = {
        .type = AudioMessageTypePlayNotification,
        .lock = api_lock_alloc_locked(),
        .play_notification =
            {
                .file_name = file_name,
                .out_result = &result,
            },
    };

    audio_send_message(instance, &msg);

    return result;
}

/* Returns an owned normalised URL, or NULL if it is not valid */
static char* audio_parse_url(const char* url) {
    char* parsed_url = NULL;

    Url* parser = url_alloc();

    do {
        if(strnlen(url, AUDIO_URL_LEN_MAX + 1) > AUDIO_URL_LEN_MAX) {
            FURI_LOG_E(TAG, "URL is too long");
            break;
        }

        if(!url_parse(parser, url)) {
            FURI_LOG_E(TAG, "Invalid URL");
            break;
        }

        parsed_url = string_slice_to_owned_cstr(url_get_part(parser, UrlPartIdRequest));

        if(strncasecmp(parsed_url, AUDIO_URL_PREFIX_HTTP, strlen(AUDIO_URL_PREFIX_HTTP)) != 0 &&
           strncasecmp(parsed_url, AUDIO_URL_PREFIX_HTTPS, strlen(AUDIO_URL_PREFIX_HTTPS)) != 0) {
            FURI_LOG_E(TAG, "Unsupported URL protocol");
            free(parsed_url);
            parsed_url = NULL;
        }
    } while(false);

    url_free(parser);

    return parsed_url;
}

AudioPlayResult audio_play_url(Audio* instance, const char* url) {
    furi_check(instance);
    furi_check(url);

    AudioPlayResult result = {.error = AudioErrorUrl};
    char* parsed_url = audio_parse_url(url);

    if(parsed_url) {
        const AudioMessage msg = {
            .type = AudioMessageTypePlayUrl,
            .lock = api_lock_alloc_locked(),
            .play_url =
                {
                    .url = parsed_url,
                    .out_result = &result,
                },
        };

        audio_send_message(instance, &msg);
    }

    return result;
}

AudioStatus audio_get_status(const Audio* instance) {
    furi_check(instance);

    AudioStatus status;
    furi_state_get(instance->status, &status);

    return status;
}

FuriState* audio_get_state(const Audio* instance) {
    furi_check(instance);
    return instance->status;
}

bool audio_stop(Audio* instance) {
    furi_check(instance);

    bool is_playing;

    const AudioMessage msg = {
        .type = AudioMessageTypeStop,
        .lock = api_lock_alloc_locked(),
        .stop =
            {
                .out_is_playing = &is_playing,
            },
    };

    audio_send_message(instance, &msg);

    return is_playing;
}

void audio_set_volume(Audio* instance, float volume) {
    furi_check(instance);
    furi_check(audio_output_is_volume_valid(volume));

    volume = roundf(volume * 100.f) / 100.f;

    atomic_store_explicit(&instance->volume, volume, memory_order_relaxed);

    const AudioMessage msg = {
        .type = AudioMessageTypeUpdateVolume,
    };

    audio_send_message(instance, &msg);
}

float audio_get_volume(Audio* instance) {
    furi_check(instance);

    return atomic_load_explicit(&instance->volume, memory_order_relaxed);
}

FuriPubSub* audio_get_pubsub(Audio* instance) {
    furi_check(instance);
    return instance->event_pubsub;
}
