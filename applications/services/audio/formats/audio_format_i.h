/**
 * @file audio_format_i.h
 * @brief Private common functions and types for AutioFormat decoders.
 */
#pragma once

#include "audio_format.h"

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

/** Must be the first member of every decoder, filled in by audio_format_alloc(). */
struct AudioFormat {
    const AudioFormatInterface* interface;
};

/**
 * @brief Find a format suitable for a file or a network stream.
 *
 * The content type is tried first, then the extension at the end of the path. Both are
 * case-insensitive.
 *
 * @note For a stream without a content type, pass an empty string and not @c NULL. The formats
 *       that cannot be recognised by their data (`.snd`) are only returned for files.
 *
 * @param[in] path pointer to a zero-terminated file path, or a URL path without the query
 * @param[in] content_type pointer to a zero-terminated `Content-Type` header value of a stream,
 *                         @c NULL for a file
 * @returns pointer to a statically allocated format, @c NULL if the format is not supported
 */
const AudioFormatInterface* audio_format_find(const char* path, const char* content_type);

/**
 * @brief Number of channels in mono/stereo formats.
 */
typedef enum {
    AudioFormatChannelCountUnknown = 0,
    AudioFormatChannelCountMono = 1,
    AudioFormatChannelCountStereo = 2,
} AudioFormatChannelCount;

/**
 * @brief Mix interleaved stereo samples down to mono.
 *
 * @param[in] stereo pointer to the source buffer (2 * frames_count samples)
 * @param[out] mono pointer to the output buffer (frames_count samples), can be equal to @p stereo
 * @param[in] frames_count number of left-right sample pairs
 */
void audio_format_mix_to_mono(const int16_t* stereo, int16_t* mono, size_t frames_count);
