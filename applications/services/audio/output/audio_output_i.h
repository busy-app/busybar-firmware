#pragma once

#include "audio_output.h"
#include "../formats/audio_format.h"

#include <stdatomic.h>

#include <furi_hal_sai.h>

#include <core/event_loop.h>

#include <toolbox/api_lock.h>

#define TAG "AudioOutput"

#define AUDIO_OUTPUT_THREAD_NAME "AudioOutput"
/* A warning logged to the CLI log stream takes ~800 bytes of stack */
#define AUDIO_OUTPUT_STACK_SIZE  (2 * 1024UL)

#define AUDIO_OUTPUT_MAX_MESSAGES (4)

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
#define AUDIO_OUTPUT_FADE_IN_SAMPLES  (AUDIO_FORMAT_SAMPLE_RATE / 1000) /* 1 ms */
#define AUDIO_OUTPUT_FADE_OUT_SAMPLES (AUDIO_FORMAT_SAMPLE_RATE / 100) /* 10 ms */

/* The fade position goes from 0 (silent) to AUDIO_OUTPUT_FADE_SCALE (full volume).
 * A multiple of both fade lengths, so that each fade takes a whole number of steps. */
#define AUDIO_OUTPUT_FADE_SCALE    (AUDIO_OUTPUT_FADE_IN_SAMPLES * AUDIO_OUTPUT_FADE_OUT_SAMPLES)
#define AUDIO_OUTPUT_FADE_IN_STEP  (AUDIO_OUTPUT_FADE_SCALE / AUDIO_OUTPUT_FADE_IN_SAMPLES)
#define AUDIO_OUTPUT_FADE_OUT_STEP (AUDIO_OUTPUT_FADE_SCALE / AUDIO_OUTPUT_FADE_OUT_SAMPLES)

/* A part of the DMA buffer to fill. When the SAI has played a half, its callback sets that half's
 * bit as a custom event. */
typedef enum {
    AudioOutputBufferPartNone = 0,
    AudioOutputBufferPartFirstHalf = (1UL << FuriHalSaiEventHalfTransfer),
    AudioOutputBufferPartSecondHalf = (1UL << FuriHalSaiEventTransferComplete),
    AudioOutputBufferPartWhole =
        (AudioOutputBufferPartFirstHalf | AudioOutputBufferPartSecondHalf),
} AudioOutputBufferPart;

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
    int32_t fade_position;
    bool is_underrun;
    int16_t buffer[AUDIO_OUTPUT_BUFFER_DEPTH];
};
