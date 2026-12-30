/**
 * @file audio_decoder.h
 * @brief Decodes audio ahead of playback into a buffer of samples.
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
 * Network streams would block the event loop for too long. They are decoded in another thread (the
 * external writer), see audio_decoder_start_external().
 *
 * Threading:
 * - audio_decoder_read(): a single reader thread
 * - audio_decoder_write_external(), audio_decoder_finish_external(): the external writer thread
 * - audio_decoder_is_ready(): any thread
 * - all other functions and the ready callback: the event loop thread
 */
#pragma once

#include "formats/audio_format.h"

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
 * @param[in,out] event_loop pointer to the event loop of the current thread, must never be freed
 * @param[in] ready_samples_count number of decoded samples needed to report readiness,
 *                                must not exceed the decoder buffer depth
 * @param[in] callback pointer to the ready callback
 * @param[in,out] context pointer to a user-specific object (will be passed to the callback)
 * @returns pointer to the allocated instance, never freed
 */
AudioDecoder* audio_decoder_alloc(
    FuriEventLoop* event_loop,
    size_t ready_samples_count,
    AudioDecoderReadyCallback callback,
    void* context);

/**
 * @brief Discard all decoded samples and start decoding new audio.
 *
 * Decoding happens later, in the event loop.
 *
 * @warning The decoder must be stopped. audio_decoder_read() must not be called during this call.
 *          The format must not be freed until audio_decoder_stop() returns.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 * @param[in] format pointer to the AudioFormat instance, still owned by the caller
 */
void audio_decoder_start(AudioDecoder* instance, AudioFormat* format);

/**
 * @brief Stop decoding.
 *
 * The format is not used after this call. The remaining decoded samples can be read until the next
 * start. Has no effect if already stopped.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 */
void audio_decoder_stop(AudioDecoder* instance);

/**
 * @brief Discard all decoded samples and accept new ones from the external writer.
 *
 * The ready callback is not called, use audio_decoder_is_ready() instead.
 *
 * @warning The decoder must be stopped. audio_decoder_read() must not be called during this call.
 *          The external writer must finish before the next start.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 */
void audio_decoder_start_external(AudioDecoder* instance);

/**
 * @brief Write decoded samples, waiting while the buffer is full.
 *
 * @note Call from the external writer thread only.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 * @param[in] samples pointer to the samples to write
 * @param[in] samples_count number of samples to write
 * @param[in] timeout_ms maximum time to wait
 * @returns number of samples written, less than requested on timeout
 */
size_t audio_decoder_write_external(
    AudioDecoder* instance,
    const int16_t* samples,
    size_t samples_count,
    uint32_t timeout_ms);

/**
 * @brief Mark the end of the audio.
 *
 * @note Call from the external writer thread only.
 *
 * @param[in,out] instance pointer to the AudioDecoder instance
 */
void audio_decoder_finish_external(AudioDecoder* instance);

/**
 * @brief Check whether the buffer has enough samples to start the output, or all there will be.
 *
 * @note May be called from any thread.
 *
 * @param[in] instance pointer to the AudioDecoder instance
 * @returns @c true if the output can be started, @c false otherwise
 */
bool audio_decoder_is_ready(AudioDecoder* instance);

/**
 * @brief Take decoded samples without blocking.
 *
 * After an underrun, no samples are returned until the decoder is ready again. This results in one
 * long interruption instead of many short ones.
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
