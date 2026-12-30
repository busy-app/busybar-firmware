/**
 * @file audio_amplifier.h
 * @brief Speaker amplifier power control.
 *
 * The amplifier must warm up before use. It stays enabled for a while after use, so that the next
 * sound starts without a delay.
 *
 * Threading: call all functions from the event loop thread.
 */
#pragma once

#include <core/event_loop.h>

#include <stdbool.h>

/** AudioAmplifier opaque type declaration. */
typedef struct AudioAmplifier AudioAmplifier;

/**
 * @brief Warmup finished callback type.
 *
 * @param[in,out] context pointer to a user-specific object
 */
typedef void (*AudioAmplifierReadyCallback)(void* context);

/**
 * @brief Allocate an amplifier instance, initially disabled.
 *
 * @param[in,out] event_loop pointer to the event loop to run the timers on
 * @param[in] callback pointer to the warmup finished callback
 * @param[in,out] context pointer to a user-specific object (will be passed to the callback)
 * @returns pointer to the allocated instance
 */
AudioAmplifier* audio_amplifier_alloc(
    FuriEventLoop* event_loop,
    AudioAmplifierReadyCallback callback,
    void* context);

/**
 * @brief Enable the amplifier or cancel a pending disable.
 *
 * @param[in,out] instance pointer to the AudioAmplifier instance
 * @returns @c true if ready, @c false if warming up (the callback will be called when finished)
 */
bool audio_amplifier_enable(AudioAmplifier* instance);

/**
 * @brief Disable the amplifier after a delay, unless enabled again before that.
 *
 * Has no effect during the warmup.
 *
 * @param[in,out] instance pointer to the AudioAmplifier instance
 */
void audio_amplifier_disable(AudioAmplifier* instance);
