#pragma once

#include "audio.h"
#include "audio_decoder.h"
#include "audio_file.h"
#include "formats/audio_format.h"

#include <furi_hal_sai.h>

#include <storage/storage.h>

#include <toolbox/api_lock.h>

#define TAG "Audio"

#ifdef AUDIO_DEBUG
#define AUDIO_TRACE(...) FURI_LOG_D(TAG, __VA_ARGS__)
#else
#define AUDIO_TRACE(...)
#endif // AUDIO_DEBUG

#define AUDIO_MAX_MESSAGES (8)
#define AUDIO_BUFFER_DEPTH (0x1000)

#define AUDIO_VOLUME_MIN     (0.0F)
#define AUDIO_VOLUME_MAX     (1.0F)
#define AUDIO_VOLUME_DEFAULT (AUDIO_VOLUME_MAX)

#define AUDIO_SAMPLE_RATE (44100)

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
#define AUDIO_FADE_SAMPLES  (AUDIO_SAMPLE_RATE / 10)
#define AUDIO_FADE_IN_RATE  (100)
#define AUDIO_FADE_OUT_RATE (10)

#define AUDIO_AMPLIFIER_WARMUP_MS   (100)
#define AUDIO_AMPLIFIER_COOLDOWN_MS (3000)

#define AUDIO_CONFIG_FILE APP_DATA_PATH("audio.json")

typedef enum {
    AudioBufferIndexNone = 0,
    AudioBufferIndexPing = (1UL << FuriHalSaiEventHalfTransfer),
    AudioBufferIndexPong = (1UL << FuriHalSaiEventTransferComplete),
    AudioBufferIndexBoth = (AudioBufferIndexPing | AudioBufferIndexPong),
} AudioBufferIndex;

/* Custom event loop events, in addition to the AudioBufferIndex bits */
#define AUDIO_EVENT_DECODER_READY (1UL << 2)

static_assert((AUDIO_EVENT_DECODER_READY & AudioBufferIndexBoth) == 0);

typedef enum {
    AudioPlaybackStateIdle, /**< No current playback, the SAI is stopped */
    AudioPlaybackStatePriming, /**< The decoder is filling up, the SAI is stopped */
    AudioPlaybackStatePlaying, /**< The SAI outputs the decoded samples */
    AudioPlaybackStateDraining, /**< The file has ended, the SAI outputs the last samples */
    AudioPlaybackStateMax,
} AudioPlaybackState;

typedef enum {
    AudioFadeDirectionIn, //<! Raise volume
    AudioFadeDirectionOut, //<! Lower volume
    AudioFadeDirectionMAX,
} AudioFadeDirection;

typedef enum {
    AudioMessageTypePlayFile,
    AudioMessageTypeStop,
    AudioMessageTypeSetVolume,
    AudioMessageTypeGetVolume,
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
        float* get_volume;
        AudioMessagePlayFile play_file;
        float set_volume;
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

    FuriEventLoopTimer* warmup_timer;
    FuriEventLoopTimer* cooldown_timer;

    float volume;
    int32_t fade_counter;
    int16_t buffer[AUDIO_BUFFER_DEPTH];

    AudioPlaybackState playback_state;
    AudioFadeDirection fade_direction;
    bool is_amplifier_enabled;
    bool should_drop_queued;
};
