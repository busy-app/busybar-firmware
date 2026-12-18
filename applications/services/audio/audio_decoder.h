/**
 * @file audio_decoder.h
 * @brief Decodes an AudioFile ahead of playback in a dedicated thread.
 *
 * Reading and decoding an audio file blocks on the Storage service, which can be delayed for
 * more than 100 ms while other threads are busy (e.g. when an application starts). The decoder
 * thread absorbs these delays by keeping a buffer of decoded 16-bit mono samples, so that the
 * playback thread can take samples from it without blocking.
 *
 * Threading: all functions must be called from a single thread (the reader). The file passed to
 * audio_decoder_start() is used by the decoder thread until audio_decoder_stop() returns.
 */
#pragma once

#include "audio_file.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AudioDecoder AudioDecoder;

/**
 * @brief Outcome of audio_decoder_read().
 */
typedef enum {
    AudioDecoderReadStatusOk, /**< All of the requested samples were read */
    AudioDecoderReadStatusEndOfFile, /**< Fewer samples were read: the whole file has been read */
    AudioDecoderReadStatusUnderrun, /**< Fewer samples were read: the decoder is late, more will come */
    AudioDecoderReadStatusMax, /**< Number of statuses */
} AudioDecoderReadStatus;

/**
 * @brief Result of audio_decoder_read().
 */
typedef struct {
    size_t samples_count; /**< Number of samples written to the output buffer */
    AudioDecoderReadStatus status; /**< Whether and why fewer samples than requested were read */
} AudioDecoderReadResult;

/**
 * @brief Decoder ready callback type.
 *
 * Called once per audio_decoder_start(), as soon as audio_decoder_is_ready() returns @c true.
 *
 * @warning Called from the decoder thread: it must only notify the reader thread.
 *
 * @param[in,out] context pointer to a user-specific object
 */
typedef void (*AudioDecoderReadyCallback)(void* context);

/**
 * @brief Allocate a decoder and start its thread.
 *
 * @param[in] ready_samples_count number of decoded samples needed to report readiness,
 *                                must not exceed the decoder buffer depth
 * @param[in] callback pointer to the ready callback
 * @param[in,out] context pointer to a user-specific object (will be passed to the callback)
 * @returns pointer to the allocated instance, must be freed with audio_decoder_free()
 */
AudioDecoder* audio_decoder_alloc(
    size_t ready_samples_count,
    AudioDecoderReadyCallback callback,
    void* context);

/**
 * @brief Stop the decoder thread and free the instance.
 *
 * @warning The decoder must be stopped with audio_decoder_stop() first.
 *
 * @param[in] instance pointer to the AudioDecoder instance
 */
void audio_decoder_free(AudioDecoder* instance);

/**
 * @brief Discard all decoded samples and start decoding a file.
 *
 * Blocks until the decoder thread has accepted the file.
 *
 * @warning The decoder must be stopped. The file must stay open until audio_decoder_stop() returns.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 * @param[in] file pointer to an open AudioFile, still owned by the caller
 */
void audio_decoder_start(AudioDecoder* instance, AudioFile* file);

/**
 * @brief Stop decoding the current file.
 *
 * Blocks until the decoder thread no longer uses the file, which may take as long as decoding
 * one portion of samples. Does nothing if the decoder is already stopped.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 */
void audio_decoder_stop(AudioDecoder* instance);

/**
 * @brief Check whether enough samples have been decoded to start playback.
 *
 * @param[in] instance pointer to the AudioDecoder instance
 * @returns @c true if at least ready_samples_count samples are available or the whole file has
 *          been decoded, @c false otherwise
 */
bool audio_decoder_is_ready(AudioDecoder* instance);

/**
 * @brief Take decoded samples without blocking.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 * @param[out] samples pointer to the output buffer
 * @param[in] samples_count number of samples to take
 * @returns number of samples taken and the outcome of the read
 */
AudioDecoderReadResult
    audio_decoder_read(AudioDecoder* instance, int16_t* samples, size_t samples_count);

#ifdef __cplusplus
}
#endif
