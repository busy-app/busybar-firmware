/**
 * @file audio_source_network.h
 * @brief Source of encoded audio data that is received over HTTP(S).
 *
 * The received data is buffered to survive network delays. While the buffer is full, no data is
 * taken from the connection, so that the server has to wait. Once the buffer runs empty, the reads
 * are held back until it has been partially refilled, to make one long pause of many short ones.
 *
 * The instance can be connected repeatedly, each time starting from the beginning of the data.
 *
 * Redirects are not followed.
 *
 * Threading: all functions except audio_source_network_abort() block and must be called from the
 * same thread, including the AudioSource functions.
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
    AudioSourceNetworkStatusAborted, /**< audio_source_network_abort() was called */
    AudioSourceNetworkStatusConnectionFailed, /**< No valid response was received */
    AudioSourceNetworkStatusRedirected, /**< The server responded with a redirect */
    AudioSourceNetworkStatusRejected, /**< The server responded with any other status than 200 */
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
 * @brief Disconnect, if necessary, and free the instance.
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
 * @returns @c AudioSourceNetworkStatusOk on success. On any other value, the instance
 *          has been disconnected.
 */
AudioSourceNetworkStatus audio_source_network_connect(AudioSourceNetwork* instance);

/**
 * @brief Close the connection and drop the data that was not read. Does nothing if disconnected.
 *
 * @param[in,out] instance pointer to the AudioSourceNetwork instance
 */
void audio_source_network_disconnect(AudioSourceNetwork* instance);

/**
 * @brief Make the current and all future blocking calls return as soon as possible.
 *
 * @note Does not block, may be called from any thread. Cannot be undone.
 *
 * @param[in,out] instance pointer to the AudioSourceNetwork instance
 */
void audio_source_network_abort(AudioSourceNetwork* instance);

/**
 * @brief Get the generic source to read the data from.
 *
 * It may only be read while the instance is connected. A read returns less data than requested
 * at the end of the data, on a connection error or if aborted.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 * @returns pointer to the source, owned by the instance: must NOT be freed by the caller
 */
AudioSource* audio_source_network_get_source(AudioSourceNetwork* instance);

/**
 * @brief Get the content type that was received with the last successful connection.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 * @returns pointer to a zero-terminated string, empty if there is none.
 *          Valid until the next connection attempt.
 */
const char* audio_source_network_get_content_type(const AudioSourceNetwork* instance);

/**
 * @brief Check whether the last successful connection was made to a live stream (e.g. a radio).
 *
 * Such a stream can be joined at any time, so it makes sense to reconnect if it was interrupted.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 * @returns @c true if the server is known to be a live streaming one, @c false otherwise
 */
bool audio_source_network_is_live(const AudioSourceNetwork* instance);

/**
 * @brief Check whether the data ended because of an error, as opposed to being complete.
 *
 * @param[in] instance pointer to the AudioSourceNetwork instance
 * @returns @c true if the current connection was closed with an error, @c false otherwise
 */
bool audio_source_network_has_failed(const AudioSourceNetwork* instance);
