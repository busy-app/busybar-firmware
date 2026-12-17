/**
 * @file audio_format.h
 * @brief Common interface of the audio file format decoders.
 *
 * All decoders output 16-bit mono samples at @c AUDIO_FORMAT_SAMPLE_RATE.
 */
#pragma once

#include <storage/storage.h>

#define AUDIO_FORMAT_SAMPLE_RATE (44100)

#define AUDIO_FORMAT_CHANNELS_MONO   (1)
#define AUDIO_FORMAT_CHANNELS_STEREO (2)

/**
 * @brief Allocate a decoder.
 *
 * @param[in] file pointer to an open file, must outlive the decoder
 * @returns pointer to the decoder instance
 */
typedef void* (*AudioFormatAllocCallback)(File* file);

/**
 * @brief Free a decoder. Does not close the file.
 *
 * @param[in] instance pointer to the decoder instance
 */
typedef void (*AudioFormatFreeCallback)(void* instance);

/**
 * @brief Validate the file and prepare for reading samples from its beginning.
 *
 * @param[in,out] instance pointer to the decoder instance
 * @returns @c true if the file is valid and supported, @c false otherwise
 */
typedef bool (*AudioFormatOpenCallback)(void* instance);

/**
 * @brief Read the next portion of samples.
 *
 * @param[in,out] instance pointer to the decoder instance
 * @param[out] samples pointer to the output buffer
 * @param[in] samples_count number of samples to read
 * @returns number of samples read, less than requested ONLY if there is nothing more to read
 */
typedef size_t (*AudioFormatReadCallback)(void* instance, int16_t* samples, size_t samples_count);

typedef struct {
    const char* extension; /**< File extension, including the dot */
    AudioFormatAllocCallback alloc;
    AudioFormatFreeCallback free;
    AudioFormatOpenCallback open;
    AudioFormatReadCallback read;
} AudioFormat;

/**
 * @brief Find a format suitable for a file by its extension (case-insensitive).
 *
 * @param[in] path pointer to a zero-terminated file path
 * @returns pointer to a statically allocated format, @c NULL if the extension is not supported
 */
const AudioFormat* audio_format_find(const char* path);

/**
 * @brief Mix interleaved stereo samples down to mono.
 *
 * @param[in] stereo pointer to the source buffer (2 * frames_count samples)
 * @param[out] mono pointer to the output buffer (frames_count samples), can be equal to @p stereo
 * @param[in] frames_count number of left-right sample pairs
 */
void audio_format_mix_to_mono(const int16_t* stereo, int16_t* mono, size_t frames_count);
