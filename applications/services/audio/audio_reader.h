/**
 * @file audio_reader.h
 * @brief Reads samples from audio data of all supported formats, whatever its source is.
 *
 * The format is selected by the content type (streams only) or the extension, see
 * audio_format_find().
 */
#pragma once

#include "audio.h"
#include "audio_source.h"

#include <storage/storage.h>

/** AudioReader opaque type declaration. */
typedef struct AudioReader AudioReader;

/**
 * @brief Open and validate an audio file.
 *
 * @param[in] storage pointer to the Storage instance
 * @param[in] path full path to the file
 * @param[out] out_error pointer to the reason of the failure, AudioErrorNone on success
 * @returns pointer to the reader, or @c NULL if the file could not be opened, is not supported,
 *          or is currently open for writing.
 *          Must be closed with audio_reader_close().
 */
AudioReader* audio_reader_open_file(Storage* storage, const char* path, AudioError* out_error);

/**
 * @brief Open and validate audio data from an arbitrary source.
 *
 * @param[in,out] source pointer to the source, still owned by the caller. Must be at the beginning
 *                       of the data and outlive the returned instance.
 * @param[in] path file path, or a URL path without the query
 * @param[in] content_type `Content-Type` header value of a stream, may be empty. @c NULL for a file
 * @returns pointer to the reader, or @c NULL if the data is invalid or not supported.
 *          Must be closed with audio_reader_close().
 */
AudioReader*
    audio_reader_open_source(AudioSource* source, const char* path, const char* content_type);

/**
 * @brief Free the reader, and close the file if it was opened with audio_reader_open_file().
 *
 * @param[in] instance pointer to the AudioReader instance
 */
void audio_reader_close(AudioReader* instance);

/**
 * @brief Read the next portion of 16-bit mono samples.
 *
 * @param[in,out] instance pointer to the AudioReader instance
 * @param[out] samples pointer to the output buffer
 * @param[in] samples_count number of samples to read
 * @returns number of samples read, less than requested ONLY if there is nothing more to read
 */
size_t audio_reader_read(AudioReader* instance, int16_t* samples, size_t samples_count);
