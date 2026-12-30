/**
 * @file audio_stream.h
 * @brief Receives and decodes a network stream in its own thread.
 *
 * The decoded samples are written to an AudioDecoder, which must have been started with
 * audio_decoder_start_external(). An interrupted live stream is reconnected.
 *
 * Threading: all functions must be called from one thread, the one that runs the AudioDecoder.
 * None of them waits for the network.
 */
#pragma once

#include "audio_decoder.h"

/** AudioStream opaque type declaration. */
typedef struct AudioStream AudioStream;

/**
 * @brief The types of events that can occur.
 */
typedef enum {
    AudioStreamEventReady, /**< The output can be started. Occurs at most once */
    AudioStreamEventStateChanged, /**< See audio_stream_get_state() */
    AudioStreamEventFinished, /**< The stream has ended, failed or was aborted. Occurs once, last */
    AudioStreamEventMax, /**< Number of event types */
} AudioStreamEvent;

/**
 * @brief What the stream is doing now.
 */
typedef enum {
    AudioStreamStateConnecting, /**< Connecting, reconnecting, or waiting before the next attempt */
    AudioStreamStateReceiving, /**< Connected, the data is being received and decoded */
    AudioStreamStateMax, /**< Number of states */
} AudioStreamState;

/**
 * @brief The reasons why a stream can end.
 */
typedef enum {
    AudioStreamErrorNone, /**< Not ended yet, has been played to the end, or was aborted */
    AudioStreamErrorConnection, /**< Could not connect to the server, or no valid response */
    AudioStreamErrorRedirect, /**< The server responded with a redirect */
    AudioStreamErrorHttpStatus, /**< The server responded with an error */
    AudioStreamErrorFormat, /**< The data is invalid or its format is not supported */
    AudioStreamErrorInterrupted, /**< The connection was lost */
    AudioStreamErrorMax, /**< Number of reasons */
} AudioStreamError;

/**
 * @brief Stream event callback type.
 *
 * @warning Called from the stream thread: it must only notify the thread that owns the stream.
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
 * @warning Must not be called before AudioStreamEventFinished has occurred.
 *
 * @param[in] instance pointer to the AudioStream instance
 */
void audio_stream_free(AudioStream* instance);

/**
 * @brief Request the stream to finish as soon as possible.
 *
 * AudioStreamEventFinished occurs once it has, unless it already did.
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
 * @brief Get the reason why the stream has ended.
 *
 * @param[in] instance pointer to the AudioStream instance
 * @returns reason, or @c AudioStreamErrorNone if there was no error
 */
AudioStreamError audio_stream_get_error(const AudioStream* instance);
