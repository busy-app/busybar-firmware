/**
 * @file audio_source_network.h
 * @brief Source of encoded audio data received over HTTP(S).
 *
 * The data is buffered to bridge network delays:
 * - buffer full: receiving is paused, the server has to wait
 * - buffer empty: reads block until it is partially refilled
 *
 * The instance can be reconnected, each time starting from the beginning of the data.
 * Redirects are not followed.
 *
 * Threading: call all functions, including those of AudioSource, from one thread. They may block.
 * Exception: audio_source_network_abort().
 */
#pragma once

#include "audio_source.h"

/** AudioSourceNetwork opaque type declaration. */
typedef struct AudioSourceNetwork AudioSourceNetwork;

/**
 * @brief Outcome of audio_source_network_connect().
 */
typedef enum {
    AudioSourceNetworkStatusOk, /**< Connected, the data can be read */
    AudioSourceNetworkStatusAborted, /**< Aborted by audio_source_network_abort() */
    AudioSourceNetworkStatusConnectionFailed, /**< No connection or no valid response */
    AudioSourceNetworkStatusRedirected, /**< Redirect received */
    AudioSourceNetworkStatusRejected, /**< Other HTTP status than 200 received */
    AudioSourceNetworkStatusMax, /**< Number of statuses */
} AudioSourceNetworkStatus;

/**
 * @brief Allocate a source. Does not connect to the server.
 *
 * @param[in] url pointer to a zero-terminated URL (http or https), must outlive the instance
 * @returns pointer to the instance, must be freed with audio_source_network_free()
 */
AudioSourceNetwork* audio_source_network_alloc(const char* url);

/**
 * @brief Disconnect and free the instance.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 */
void audio_source_network_free(AudioSourceNetwork* instance);

/**
 * @brief Send the request and wait for the response headers.
 *
 * @warning The instance must be disconnected.
 *
 * @param[in,out] instance pointer to the AudioSourceNetwork instance
 * @returns @c AudioSourceNetworkStatusOk if connected, any other value if disconnected again
 */
AudioSourceNetworkStatus audio_source_network_connect(AudioSourceNetwork* instance);

/**
 * @brief Close the connection and drop unread data. Has no effect if disconnected.
 *
 * @param[in,out] instance pointer to the AudioSourceNetwork instance
 */
void audio_source_network_disconnect(AudioSourceNetwork* instance);

/**
 * @brief Make all current and future blocking calls return as soon as possible.
 *
 * @note Can be called from any thread. Does not block. Cannot be undone.
 *
 * @param[in,out] instance pointer to the AudioSourceNetwork instance
 */
void audio_source_network_abort(AudioSourceNetwork* instance);

/**
 * @brief Get the source to read the data from.
 *
 * Read only while connected. A short read means end of data, connection error or abort.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 * @returns pointer to the source, owned by the instance (do NOT free)
 */
AudioSource* audio_source_network_get_source(AudioSourceNetwork* instance);

/**
 * @brief Get the content type of the last successful connection.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 * @returns pointer to a zero-terminated string, empty if unknown. Valid until the next connect.
 */
const char* audio_source_network_get_content_type(const AudioSourceNetwork* instance);

/**
 * @brief Check whether the last successful connection was to a live stream (e.g. a radio).
 *
 * Live streams can be joined at any time, and therefore reconnected after an interruption.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 * @returns @c true if the server reported a live stream of unknown size, @c false otherwise
 */
bool audio_source_network_is_live(const AudioSourceNetwork* instance);

/**
 * @brief Check whether the data ended because of an error.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 * @returns @c true if the connection failed, @c false otherwise
 */
bool audio_source_network_has_failed(const AudioSourceNetwork* instance);
