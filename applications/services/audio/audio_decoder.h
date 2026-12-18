/**
 * @file audio_decoder.h
 * @brief Decodes an AudioFile ahead of playback into a buffer of samples.
 *
 * Reading and decoding an audio file blocks on the Storage service, which can be delayed for
 * more than 100 ms while other threads are busy (e.g. when an application starts). The decoder
 * absorbs these delays by keeping a buffer of decoded 16-bit mono samples, so that the output
 * thread can take samples from it without blocking.
 *
 * The decoder runs on the FuriEventLoop passed to audio_decoder_alloc(): while the buffer has free
 * space, it decodes one portion of samples per event, so that the other events of that loop are
 * processed in between.
 *
 * Threading: audio_decoder_read() is called from a single other thread (the reader). All other
 * functions must be called from the thread that runs the event loop (the writer), which is also
 * the thread that calls the ready callback.
 */
#pragma once

#include "audio_file.h"

#include <core/event_loop.h>

#ifdef __cplusplus
extern "C" {
#endif

/** AudioDecoder opaque type declaration. */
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
 * Called from the event loop thread once per audio_decoder_start(), as soon as at least
 * ready_samples_count samples have been decoded, or the whole file if it is shorter.
 *
 * @note The callback may call audio_decoder_stop(), but not audio_decoder_start().
 *
 * @param[in,out] context pointer to a user-specific object
 */
typedef void (*AudioDecoderReadyCallback)(void* context);

/**
 * @brief Allocate a decoder that runs on an event loop.
 *
 * @param[in,out] event_loop pointer to the event loop of the current thread, must outlive the decoder
 * @param[in] ready_samples_count number of decoded samples needed to report readiness,
 *                                must not exceed the decoder buffer depth
 * @param[in] callback pointer to the ready callback
 * @param[in,out] context pointer to a user-specific object (will be passed to the callback)
 * @returns pointer to the allocated instance, must be freed with audio_decoder_free()
 */
AudioDecoder* audio_decoder_alloc(
    FuriEventLoop* event_loop,
    size_t ready_samples_count,
    AudioDecoderReadyCallback callback,
    void* context);

/**
 * @brief Free the decoder.
 *
 * @warning The decoder must be stopped with audio_decoder_stop() first.
 *
 * @param[in] instance pointer to the AudioDecoder instance
 */
void audio_decoder_free(AudioDecoder* instance);

/**
 * @brief Discard all decoded samples and start decoding a file.
 *
 * Decoding happens later, in the event loop.
 *
 * @warning The decoder must be stopped, and the reader must not call audio_decoder_read()
 *          during this call. The file must stay open until audio_decoder_stop() returns.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 * @param[in] file pointer to an open AudioFile, still owned by the caller
 */
void audio_decoder_start(AudioDecoder* instance, AudioFile* file);

/**
 * @brief Stop decoding the current file.
 *
 * The file is no longer used once this returns. The decoded samples that are still in the buffer
 * can be read until the next audio_decoder_start(). Does nothing if the decoder is already stopped.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 */
void audio_decoder_stop(AudioDecoder* instance);

/**
 * @brief Take decoded samples without blocking.
 *
 * @note This is the only function that may be called from the reader thread.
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
