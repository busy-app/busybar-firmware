#pragma once

#include "audio_output.h"

#include <stdatomic.h>

#include <furi_hal_sai.h>

#include <core/thread.h>
#include <core/event_loop.h>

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

void audio_output_send_message(AudioOutput* instance, AudioOutputMessage* message);
