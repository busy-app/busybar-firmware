#pragma once

#include "audio.h"
#include "audio_amplifier.h"
#include "audio_decoder.h"
#include "audio_source_file.h"
#include "audio_stream.h"

#include "formats/audio_format.h"
#include "output/audio_output.h"

#include <stdatomic.h>

#include <storage/storage.h>

#include <toolbox/api_lock.h>

#define TAG "Audio"

#ifdef AUDIO_DEBUG
#define AUDIO_TRACE(...) FURI_LOG_D(TAG, __VA_ARGS__)
#else
#define AUDIO_TRACE(...)
#endif // AUDIO_DEBUG

#define AUDIO_MAX_MESSAGES (8)

#define AUDIO_VOLUME_DEFAULT (AUDIO_OUTPUT_VOLUME_MAX)

// More than the output buffer, to survive Storage stalls right after the start
#define AUDIO_PRIMING_SAMPLES (3 * AUDIO_OUTPUT_BUFFER_DEPTH)

// Fetch, which is also used by the JS apps, gives up on a silent server after 10 s.
// Whoever waits for the stream over HTTP must get the response earlier.
#define AUDIO_STREAM_START_TIMEOUT_MS (7000)

#define AUDIO_CONFIG_FILE APP_DATA_PATH("audio.json")

typedef enum {
    AudioCustomEventOutputFinished = 1UL << 0,
    AudioCustomEventStreamReady = 1UL << 1,
    AudioCustomEventStreamStateChanged = 1UL << 2,
    AudioCustomEventStreamFinished = 1UL << 3,
} AudioCustomEvent;

typedef enum {
    AudioPlaybackStateIdle, /**< No current playback, the output is stopped */
    AudioPlaybackStatePriming, /**< The decoder is filling up, the output is stopped */
    AudioPlaybackStatePlaying, /**< The output plays the decoded samples until it reports finished */
    AudioPlaybackStateStopping, /**< The output is stopped, the stream has yet to finish */
    AudioPlaybackStateMax,
} AudioPlaybackState;

typedef enum {
    AudioMessageTypePlayFile,
    AudioMessageTypePlayNotification,
    AudioMessageTypePlayUrl,
    AudioMessageTypeStop,
    AudioMessageTypeUpdateVolume,
    AudioMessageTypeMax,
} AudioMessageType;

typedef struct {
    const char* file_name;
    AudioPlayResult* out_result;
} AudioMessagePlayFile;

typedef struct {
    char* url; /**< Owned by the service once the message is sent */
    AudioPlayResult* out_result;
} AudioMessagePlayUrl;

typedef struct {
    bool* out_is_playing;
} AudioMessageStop;

typedef struct {
    AudioMessageType type;
    FuriApiLock lock;
    union {
        AudioMessagePlayFile play_file;
        AudioMessagePlayFile play_notification;
        AudioMessagePlayUrl play_url;
        AudioMessageStop stop;
    };
} AudioMessage;

/* Either a file or a stream. The stream is only started when it becomes the current playback. */
typedef struct {
    AudioSource* file_source;
    AudioFormat* file_format;
    char* url;
    AudioPlaybackId id;
    AudioError error;
    bool is_output_started;
    bool is_notification;
} AudioPlayback;

struct Audio {
    FuriEventLoop* event_loop;
    FuriMessageQueue* message_queue;
    FuriPubSub* event_pubsub;
    FuriState* status;

    Storage* storage;
    AudioPlayback current;
    AudioPlayback queued;
    AudioPlaybackId last_playback_id;
    AudioStream* stream;
    bool is_stream_finished;
    AudioDecoder* decoder;
    AudioOutput* output;
    AudioAmplifier* amplifier;

    FuriEventLoopTimer* stream_start_timer;

    /* Written by audio_set_volume(), read by the service thread and audio_get_volume() */
    _Atomic float volume;
    AudioPlaybackState playback_state;
    bool is_stop_requested; /**< The queued playback ends together with the current one */
};

// Playback management
AudioPlayResult
    audio_playback_play_file(Audio* instance, const char* file_name, bool is_notification);

AudioPlayResult audio_playback_play_url(Audio* instance, char* url);

bool audio_playback_can_play_notification(const Audio* instance);

bool audio_playback_stop(Audio* instance);

void audio_playback_start_queued(Audio* instance);

void audio_playback_start_output(Audio* instance);

void audio_playback_update_status(Audio* instance);

void audio_playback_handle_output_finished(Audio* instance);

void audio_playback_handle_stream_ready(Audio* instance);

void audio_playback_handle_stream_finished(Audio* instance);

void audio_playback_handle_stream_start_timeout(Audio* instance);
