/**
 * @file audio_file.h
 * @brief Reads samples from audio files of all supported formats.
 *
 * The format is selected by the file extension (case-insensitive).
 */
#pragma once

#include "audio.h"
#include "formats/audio_format.h"

#include <storage/storage.h>

typedef struct AudioFile AudioFile;

/**
 * @brief Open and validate an audio file.
 *
 * @param[in] storage pointer to the Storage instance
 * @param[in] path full path to the file
 * @param[out] out_error pointer to the reason of the failure, AudioErrorNone on success
 * @returns pointer to the opened file, or @c NULL if it could not be opened, is not supported,
 *          or is currently open for writing.
 *          Must be closed with audio_file_close().
 */
AudioFile* audio_file_open(Storage* storage, const char* path, AudioError* out_error);

/**
 * @brief Open and validate audio data from an arbitrary source.
 *
 * @param[in,out] source pointer to the source, still owned by the caller. Must be at the beginning
 *                       of the data and outlive the returned instance.
 * @param[in] interface pointer to the interface of the data format
 * @returns pointer to the opened instance, or @c NULL if the data is invalid or not supported.
 *          Must be closed with audio_file_close().
 */
AudioFile* audio_file_open_source(AudioSource* source, const AudioFormatInterface* interface);

/**
 * @brief Close the file and free the instance.
 *
 * @param[in] instance pointer to the AudioFile instance
 */
void audio_file_close(AudioFile* instance);

/**
 * @brief Read the next portion of 16-bit mono samples.
 *
 * @param[in,out] instance pointer to the AudioFile instance
 * @param[out] samples pointer to the output buffer
 * @param[in] samples_count number of samples to read
 * @returns number of samples read, less than requested ONLY if there is nothing more to read
 */
size_t audio_file_read(AudioFile* instance, int16_t* samples, size_t samples_count);
