/**
 * @file audio_format.h
 * @brief Common interface of the audio file format decoders.
 *
 * All decoders output 16-bit mono samples at 44.1 kHz.
 */
#pragma once

#include "../audio_source.h"

/** Size of a single decoded sample in bytes. */
#define AUDIO_FORMAT_SAMPLE_SIZE (sizeof(int16_t))

/** Sample rate for the decoder output in Hertz. */
#define AUDIO_FORMAT_SAMPLE_RATE (44100)

/**
 * @brief AudioFormat instance opaque type.
 */
typedef void AudioFormat;

/**
 * @brief Allocate a decoder.
 *
 * @param[in] source pointer to the source of encoded data, must outlive the decoder
 * @returns pointer to the decoder instance
 */
typedef AudioFormat* (*AudioFormatAllocCallback)(AudioSource* source);

/**
 * @brief Free a decoder. Does not free the source.
 *
 * @param[in] instance pointer to the decoder instance
 */
typedef void (*AudioFormatFreeCallback)(AudioFormat* instance);

/**
 * @brief Validate the data and prepare for reading samples from its beginning.
 *
 * The source must be at the beginning of the data.
 *
 * @param[in,out] instance pointer to the decoder instance
 * @returns @c true if the file is valid and supported, @c false otherwise
 */
typedef bool (*AudioFormatOpenCallback)(AudioFormat* instance);

/**
 * @brief Read the next portion of samples.
 *
 * @param[in,out] instance pointer to the decoder instance
 * @param[out] samples pointer to the output buffer
 * @param[in] samples_count number of samples to read
 * @returns number of samples read, less than requested ONLY if there is nothing more to read
 */
typedef size_t (
    *AudioFormatReadCallback)(AudioFormat* instance, int16_t* samples, size_t samples_count);

typedef struct {
    const char* extension; /**< File extension, including the dot */
    const char* const* content_types; /**< NULL-terminated list, or NULL if cannot be streamed */
    AudioFormatAllocCallback alloc;
    AudioFormatFreeCallback free;
    AudioFormatOpenCallback open;
    AudioFormatReadCallback read;
} AudioFormatInterface;

/**
 * @brief Find a format suitable for a file by its extension (case-insensitive).
 *
 * @param[in] path pointer to a zero-terminated file path
 * @returns pointer to a statically allocated format, @c NULL if the extension is not supported
 */
const AudioFormatInterface* audio_format_find(const char* path);

/**
 * @brief Find a format suitable for a network stream.
 *
 * The content type is tried first, then the extension at the end of the path. The formats that
 * cannot be recognised by their data (`.snd`) are never returned.
 *
 * @param[in] content_type pointer to a zero-terminated `Content-Type` header value, may be empty
 * @param[in] path pointer to a zero-terminated URL path, without the query
 * @returns pointer to a statically allocated format, @c NULL if the format is not supported
 */
const AudioFormatInterface*
    audio_format_find_for_stream(const char* content_type, const char* path);
