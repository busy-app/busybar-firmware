/**
 * @file audio_stream.h
 * @brief Receives and decodes a network stream in its own thread.
 *
 * Writes the samples to an AudioDecoder started with audio_decoder_start_external().
 * Reconnects interrupted live streams.
 *
 * Threading: call all functions from the thread that runs the AudioDecoder. They do not wait for
 * the network.
 */
#pragma once

#include "audio_decoder.h"

/** AudioStream opaque type declaration. */
typedef struct AudioStream AudioStream;

/**
 * @brief Stream events.
 */
typedef enum {
    AudioStreamEventReady, /**< The output can be started. Occurs once or never */
    AudioStreamEventStateChanged, /**< See audio_stream_get_state() */
    AudioStreamEventFinished, /**< Ended, failed or aborted. Occurs once, always last */
    AudioStreamEventMax, /**< Number of event types */
} AudioStreamEvent;

/**
 * @brief Stream states.
 */
typedef enum {
    AudioStreamStateConnecting, /**< Connecting or waiting to reconnect */
    AudioStreamStateReceiving, /**< Receiving and decoding data */
    AudioStreamStateMax, /**< Number of states */
} AudioStreamState;

/**
 * @brief Reasons for the end of a stream.
 */
typedef enum {
    AudioStreamErrorNone, /**< Not ended yet, completed or aborted */
    AudioStreamErrorConnection, /**< No connection or no valid response */
    AudioStreamErrorRedirect, /**< Redirect received */
    AudioStreamErrorHttpStatus, /**< HTTP error status received */
    AudioStreamErrorFormat, /**< Invalid or unsupported data */
    AudioStreamErrorInterrupted, /**< Connection lost */
    AudioStreamErrorMax, /**< Number of reasons */
} AudioStreamError;

/**
 * @brief Stream event callback type.
 *
 * @warning Called from the stream thread. Must only notify the owner thread.
 *
 * @param[in] event event that occurred
 * @param[in,out] context pointer to a user-specific object
 */
typedef void (*AudioStreamEventCallback)(AudioStreamEvent event, void* context);

/**
 * @brief Allocate a stream and start receiving it.
 *
 * @param[in] url pointer to a zero-terminated URL (http or https), copied by the stream
 * @param[in,out] decoder pointer to the AudioDecoder to write the samples to
 * @param[in] callback pointer to the event callback
 * @param[in,out] context pointer to a user-specific object (will be passed to the callback)
 * @returns pointer to the allocated instance, must be freed with audio_stream_free()
 */
AudioStream* audio_stream_alloc(
    const char* url,
    AudioDecoder* decoder,
    AudioStreamEventCallback callback,
    void* context);

/**
 * @brief Free the stream.
 *
 * @warning Call only after AudioStreamEventFinished.
 *
 * @param[in] instance pointer to the AudioStream instance
 */
void audio_stream_free(AudioStream* instance);

/**
 * @brief Request the stream to finish as soon as possible.
 *
 * AudioStreamEventFinished follows, unless it has already occurred.
 *
 * @param[in,out] instance pointer to the AudioStream instance
 */
void audio_stream_abort(AudioStream* instance);

/**
 * @brief Get the current state.
 *
 * @param[in] instance pointer to the AudioStream instance
 * @returns current state
 */
AudioStreamState audio_stream_get_state(const AudioStream* instance);

/**
 * @brief Get the reason for the end of the stream.
 *
 * @param[in] instance pointer to the AudioStream instance
 * @returns reason, @c AudioStreamErrorNone if there was no error
 */
AudioStreamError audio_stream_get_error(const AudioStream* instance);
