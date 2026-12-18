/**
 * @file audio_output.h
 * @brief Plays decoded samples through the SAI in a high-priority thread.
 *
 * The output thread copies samples from an AudioDecoder into the SAI buffer and applies the
 * volume and fade. It must refill each buffer half within about 46 ms, so it never waits for
 * other services.
 *
 * After a successful audio_output_start(), the finished callback is called exactly once, when
 * the SAI stops: at the end of the file, or after audio_output_fade_out().
 *
 * Threading: call all functions from one thread, the one that runs the AudioDecoder.
 * They return quickly: the output thread never waits for other services.
 */
#pragma once

#include "../audio_decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Depth of the DMA buffer in samples, also the number of samples taken by audio_output_start() */
#define AUDIO_OUTPUT_BUFFER_DEPTH (0x1000)

/** AudioOutput opaque type declaration. */
typedef struct AudioOutput AudioOutput;

/**
 * @brief Output finished callback type.
 *
 * @warning Called from the output thread: it must only notify the thread that owns the output.
 *
 * @param[in,out] context pointer to a user-specific object
 */
typedef void (*AudioOutputFinishedCallback)(void* context);

/**
 * @brief Allocate an output, take over the SAI and start the output thread.
 *
 * @param[in] decoder pointer to the AudioDecoder to take samples from, must outlive the output
 * @param[in] volume initial volume value, from 0.0 (mute) to 1.0 (full volume)
 * @param[in] callback pointer to the finished callback
 * @param[in,out] context pointer to a user-specific object (will be passed to the callback)
 * @returns pointer to the allocated instance, must be freed with audio_output_free()
 */
AudioOutput* audio_output_alloc(
    AudioDecoder* decoder,
    float volume,
    AudioOutputFinishedCallback callback,
    void* context);

/**
 * @brief Stop the output thread and free the instance.
 *
 * @warning The output must be stopped: never started, or finished.
 *
 * @param[in] instance pointer to the AudioOutput instance
 */
void audio_output_free(AudioOutput* instance);

/**
 * @brief Fill the DMA buffer from the decoder and start the SAI, fading in.
 *
 * @warning The output must be stopped: never started, or finished.
 *
 * @param[in,out] instance pointer to the AudioOutput instance
 * @returns @c true if the SAI has started, @c false if the decoder had no samples at all,
 *          in which case the finished callback is not called
 */
bool audio_output_start(AudioOutput* instance);

/**
 * @brief Fade out and stop the SAI once the output is silent.
 *
 * Does nothing if the output is stopped or has already finished.
 *
 * @param[in,out] instance pointer to the AudioOutput instance
 */
void audio_output_fade_out(AudioOutput* instance);

/**
 * @brief Set the output volume, applied from the next portion of samples.
 *
 * Does not block: the output thread reads the new value when it next refills the DMA buffer.
 *
 * @param[in,out] instance pointer to the AudioOutput instance
 * @param[in] volume new volume value, from 0.0 (mute) to 1.0 (full volume)
 */
void audio_output_set_volume(AudioOutput* instance, float volume);

#ifdef __cplusplus
}
#endif
