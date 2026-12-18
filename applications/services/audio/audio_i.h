#pragma once

#include "audio.h"
#include "audio_decoder.h"
#include "audio_file.h"

#include "output/audio_output.h"
#include "formats/audio_format.h"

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

#define AUDIO_VOLUME_MIN     (0.0F)
#define AUDIO_VOLUME_MAX     (1.0F)
#define AUDIO_VOLUME_DEFAULT (AUDIO_VOLUME_MAX)

#define AUDIO_AMPLIFIER_WARMUP_MS   (100)
#define AUDIO_AMPLIFIER_COOLDOWN_MS (3000)

#define AUDIO_CONFIG_FILE APP_DATA_PATH("audio.json")

#define AUDIO_EVENT_OUTPUT_FINISHED (1UL << 0)

typedef enum {
    AudioPlaybackStateIdle, /**< No current playback, the output is stopped */
    AudioPlaybackStatePriming, /**< The decoder is filling up, the output is stopped */
    AudioPlaybackStatePlaying, /**< The output plays the decoded samples until it reports finished */
    AudioPlaybackStateMax,
} AudioPlaybackState;

typedef enum {
    AudioMessageTypePlayFile,
    AudioMessageTypeStop,
    AudioMessageTypeUpdateVolume,
    AudioMessageTypeMax,
} AudioMessageType;

typedef struct {
    const char* file_name;
    AudioPlayResult* out_result;
} AudioMessagePlayFile;

typedef struct {
    AudioMessageType type;
    FuriApiLock lock;
    bool* result;
    union {
        AudioMessagePlayFile play_file;
    };
} AudioMessage;

typedef struct {
    AudioFile* file;
    AudioPlaybackId id;
} AudioPlayback;

struct Audio {
    FuriEventLoop* event_loop;
    FuriMessageQueue* message_queue;
    FuriPubSub* event_pubsub;

    Storage* storage;
    AudioPlayback current;
    AudioPlayback queued;
    AudioPlaybackId last_playback_id;
    AudioDecoder* decoder;
    AudioOutput* output;

    FuriEventLoopTimer* warmup_timer;
    FuriEventLoopTimer* cooldown_timer;

    /* Written by audio_set_volume(), read by the service thread and audio_get_volume() */
    _Atomic float volume;
    AudioPlaybackState playback_state;
    bool is_amplifier_enabled;
    bool should_drop_queued;
};
