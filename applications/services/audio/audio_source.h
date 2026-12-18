/**
 * @file audio_source.h
 * @brief Sources of encoded audio data for the format decoders.
 *
 * A source is read strictly forward: it can only read or skip the next bytes, never
 * seek back. This keeps the decoders usable with sources that have no random access.
 */
#pragma once

#include <storage/storage.h>

/** AudioSource opaque type declaration. */
typedef struct AudioSource AudioSource;

/**
 * @brief Open a file as an audio source.
 *
 * @param[in] storage pointer to the Storage instance
 * @param[in] path full path to the file
 * @returns pointer to the source, or @c NULL if the file could not be opened
 *          or is currently open for writing. Must be freed with audio_source_free().
 */
AudioSource* audio_source_alloc_file(Storage* storage, const char* path);

/**
 * @brief Close the underlying data and free the source.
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
 * @brief Move the read position.
 *
 * @param[in,out] instance pointer to the AudioSource instance
 * @param[in] offset new read position, in bytes from the start of the data
 * @returns @c true on success, @c false on error
 */
bool audio_source_seek(AudioSource* instance, uint32_t offset);

/**
 * @brief Get the total size of the data, independent of the current read position.
 *
 * @param[in] instance pointer to the AudioSource instance
 * @returns size of the data in bytes
 */
uint64_t audio_source_get_size(AudioSource* instance);
