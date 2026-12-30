/**
 * @file audio_amplifier.h
 * @brief Power control of the speaker amplifier.
 *
 * The amplifier needs some time to warm up before it can be used, and is kept enabled for a while
 * after it was used, so that the next sound can be played without a delay.
 *
 * Threading: all functions must be called from the thread that runs the event loop.
 */
#pragma once

#include <core/event_loop.h>

#include <stdbool.h>

/** AudioAmplifier opaque type declaration. */
typedef struct AudioAmplifier AudioAmplifier;

/**
 * @brief Callback type for the end of the warmup.
 *
 * @param[in,out] context pointer to a user-specific object
 */
typedef void (*AudioAmplifierReadyCallback)(void* context);

/**
 * @brief Allocate an amplifier instance. The amplifier is initially disabled.
 *
 * @param[in,out] event_loop pointer to the event loop to run the timers on
 * @param[in] callback pointer to the function to be called when the warmup is done
 * @param[in,out] context pointer to a user-specific object (will be passed to the callback)
 * @returns pointer to the allocated instance
 */
AudioAmplifier* audio_amplifier_alloc(
    FuriEventLoop* event_loop,
    AudioAmplifierReadyCallback callback,
    void* context);

/**
 * @brief Enable the amplifier, or keep it enabled if it was about to be disabled.
 *
 * @param[in,out] instance pointer to the AudioAmplifier instance
 * @returns @c true if the amplifier can be used right away, @c false if it is warming up:
 *          the callback will be called when it is done
 */
bool audio_amplifier_enable(AudioAmplifier* instance);

/**
 * @brief Disable the amplifier after a delay, unless it is enabled again in the meantime.
 *
 * Has no effect during the warmup: call it from the ready callback if the amplifier is not needed.
 *
 * @param[in,out] instance pointer to the AudioAmplifier instance
 */
void audio_amplifier_disable(AudioAmplifier* instance);
