/**
 * @file audio_source.h
 * @brief Sources of encoded audio data for the format decoders.
 *
 * A source is read strictly forward: it can only read or skip the next bytes, never
 * seek back. This keeps the decoders usable with sources that have no random access.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** AudioSource opaque type declaration. */
typedef struct AudioSource AudioSource;

/**
 * @brief Close the underlying data and free the source.
 *
 * Applies to the sources of all types.
 *
 * @param[in] instance pointer to the AudioSource instance
 */
void audio_source_free(AudioSource* instance);

/**
 * @brief Read the next portion of bytes.
 *
 * @param[in,out] instance pointer to the AudioSource instance
 * @param[out] data pointer to the output buffer
 * @param[in] data_size number of bytes to read
 * @returns number of bytes read, less than requested ONLY at the end of data or on error
 */
size_t audio_source_read(AudioSource* instance, void* data, size_t data_size);

/**
 * @brief Skip the next portion of bytes.
 *
 * @param[in,out] instance pointer to the AudioSource instance
 * @param[in] data_size number of bytes to skip
 * @returns @c true on success, @c false on error
 */
bool audio_source_skip(AudioSource* instance, size_t data_size);

/**
 * @brief Get the total size of the data, independent of the current read position.
 *
 * @param[in] instance pointer to the AudioSource instance
 * @param[out] size size of the data in bytes, left unchanged if it is not known
 * @returns @c true on success, @c false if the size is not known in advance (e.g. a live stream)
 */
bool audio_source_get_size(AudioSource* instance, uint64_t* size);
