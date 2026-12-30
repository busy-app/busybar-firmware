#include "audio_amplifier.h"

#include <core/check.h>
#include <core/event_loop_timer.h>
#include <core/kernel.h>

#include <furi_hal_sai.h>

#define AUDIO_AMPLIFIER_WARMUP_MS   (100)
#define AUDIO_AMPLIFIER_COOLDOWN_MS (3000)

typedef enum {
    AudioAmplifierStateDisabled,
    AudioAmplifierStateWarmup,
    AudioAmplifierStateReady,
    AudioAmplifierStateCooldown,
    AudioAmplifierStateMax,
} AudioAmplifierState;

struct AudioAmplifier {
    FuriEventLoopTimer* warmup_timer;
    FuriEventLoopTimer* cooldown_timer;
    AudioAmplifierReadyCallback callback;
    void* context;
    AudioAmplifierState state;
};

static void audio_amplifier_warmup_timer_callback(void* context) {
    furi_assert(context);
    AudioAmplifier* instance = context;
    furi_check(instance->state == AudioAmplifierStateWarmup);

    instance->state = AudioAmplifierStateReady;
    instance->callback(instance->context);
}

static void audio_amplifier_cooldown_timer_callback(void* context) {
    furi_assert(context);
    AudioAmplifier* instance = context;
    furi_check(instance->state == AudioAmplifierStateCooldown);

    furi_hal_sai_disable_amplifier();
    instance->state = AudioAmplifierStateDisabled;
}

AudioAmplifier* audio_amplifier_alloc(
    FuriEventLoop* event_loop,
    AudioAmplifierReadyCallback callback,
    void* context) {
    furi_check(event_loop);
    furi_check(callback);

    AudioAmplifier* instance = malloc(sizeof(AudioAmplifier));

    instance->warmup_timer = furi_event_loop_timer_alloc(
        event_loop, audio_amplifier_warmup_timer_callback, FuriEventLoopTimerTypeOnce, instance);
    instance->cooldown_timer = furi_event_loop_timer_alloc(
        event_loop, audio_amplifier_cooldown_timer_callback, FuriEventLoopTimerTypeOnce, instance);
    instance->callback = callback;
    instance->context = context;

    return instance;
}

bool audio_amplifier_enable(AudioAmplifier* instance) {
    furi_check(instance);

    if(instance->state == AudioAmplifierStateDisabled) {
        furi_hal_sai_enable_amplifier();
        furi_event_loop_timer_start(
            instance->warmup_timer, furi_ms_to_ticks(AUDIO_AMPLIFIER_WARMUP_MS));
        instance->state = AudioAmplifierStateWarmup;

    } else if(instance->state == AudioAmplifierStateCooldown) {
        furi_event_loop_timer_stop(instance->cooldown_timer);
        instance->state = AudioAmplifierStateReady;
    }

    return instance->state == AudioAmplifierStateReady;
}

void audio_amplifier_disable(AudioAmplifier* instance) {
    furi_check(instance);

    if(instance->state == AudioAmplifierStateReady) {
        furi_event_loop_timer_start(
            instance->cooldown_timer, furi_ms_to_ticks(AUDIO_AMPLIFIER_COOLDOWN_MS));
        instance->state = AudioAmplifierStateCooldown;
    }
}
