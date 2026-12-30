/**
 * @file audio_format.h
 * @brief Decoders of all supported audio formats.
 *
 * All decoders output 16-bit mono samples at 44.1 kHz.
 *
 * The format is selected by the content type (streams only), then by the extension at the end of
 * the path. Both are case-insensitive. The formats that cannot be recognised by their data (`.snd`)
 * are only supported for files.
 */
#pragma once

#include "../audio_source.h"

/** Size of a single decoded sample in bytes. */
#define AUDIO_FORMAT_SAMPLE_SIZE (sizeof(int16_t))

/** Sample rate for the decoder output in Hertz. */
#define AUDIO_FORMAT_SAMPLE_RATE (44100)

/** AudioFormat opaque type declaration. */
typedef struct AudioFormat AudioFormat;

/**
 * @brief Allocate a decoder suitable for the data and validate the beginning of the data.
 *
 * @note For a stream without a content type, pass an empty string and not @c NULL.
 *
 * @param[in,out] source pointer to the source, still owned by the caller. Must be at the beginning
 *                       of the data and outlive the returned instance.
 * @param[in] path file path, or a URL path without the query
 * @param[in] content_type `Content-Type` header value of a stream, @c NULL for a file
 * @returns pointer to the decoder, or @c NULL if the data is invalid or not supported.
 *          Must be freed with audio_format_free().
 */
AudioFormat* audio_format_alloc(AudioSource* source, const char* path, const char* content_type);

/**
 * @brief Free a decoder. Does not free the source.
 *
 * @param[in] instance pointer to the AudioFormat instance
 */
void audio_format_free(AudioFormat* instance);

/**
 * @brief Read the next portion of samples.
 *
 * @param[in,out] instance pointer to the AudioFormat instance
 * @param[out] samples pointer to the output buffer
 * @param[in] samples_count number of samples to read
 * @returns number of samples read, less than requested ONLY if there is nothing more to read
 */
size_t audio_format_read(AudioFormat* instance, int16_t* samples, size_t samples_count);
