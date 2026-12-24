#include "soft_off/storage_macros.h"
#include <furi.h>

#include <loader/loader.h>

#include <gui/gui.h>
#include <gui/modules/anim_player.h>
#include <low_power/low_power.h>

#define TAG "SoftOff"

typedef enum {
    SoftOffThreadFlagExit = 1 << 0,
    SoftOffThreadFlagAnimationCompleted = 1 << 1,
} SoftOffThreadFlag;

static bool soft_off_signal_callback(uint32_t signal, void* arg, void* context) {
    UNUSED(arg);

    furi_check(context);

    FuriThreadId thread_id = context;

    if(signal == FuriSignalExit) {
        furi_thread_flags_set(thread_id, SoftOffThreadFlagExit);
        return true;
    }

    return false;
}

static void soft_off_animation_finished_callback(
    AnimPlayer* anim_player,
    const AnimFileFrameInfo* frame,
    void* context) {
    furi_assert(context);
    UNUSED(anim_player);

    if(frame->flags & AnimFileFrameFlagFinished) {
        FuriThreadId thread_id = context;
        furi_thread_flags_set(thread_id, SoftOffThreadFlagAnimationCompleted);
    }
}

static const char* soft_off_get_anim_path(LowPower* low_power) {
    static const char* const soft_off_anim_path_map[] = {
        [LowPowerModeSleepAfterHoldoff] = SOFT_OFF_ANIM_PATH("turn_off_72x16.anim"),
        [LowPowerModeDisabled] = SOFT_OFF_ANIM_PATH("screen_off_72x16.anim"),
    };

    static_assert(COUNT_OF(soft_off_anim_path_map) == LowPowerModeMAX);

    LowPowerSleepSettings sleep_settings;
    if(low_power_get_sleep_settings(low_power, &sleep_settings) != LowPowerStatusOk) {
        sleep_settings.mode = LowPowerModeSleepAfterHoldoff;
        FURI_LOG_E(TAG, "Failed to get sleep settings");
    }

    return soft_off_anim_path_map[sleep_settings.mode];
}

int32_t soft_off_app(void* arg) {
    UNUSED(arg);
    Loader* loader = furi_record_open(RECORD_LOADER);
    loader_set_priority(loader, 0);

    Gui* gui = furi_record_open(RECORD_GUI);
    LowPower* low_power = furi_record_open(RECORD_LOW_POWER);

    FuriThread* thread = furi_thread_get_current();
    FuriThreadId thread_id = furi_thread_get_id(thread);

    furi_thread_set_signal_callback(thread, soft_off_signal_callback, thread_id);

    AnimPlayer* anim_player;
    const char* anim_path = soft_off_get_anim_path(low_power);

    with_gui(gui, {
        GuiLayer* layer = gui_get_layer(gui, GuiLayerIdMain);
        Widget* root = gui_layer_get_root_widget(layer, GuiDisplayIdFront);

        anim_player = anim_player_alloc(root);
        anim_player_set_source(anim_player, anim_path);
        anim_player_set_frame_callback(
            anim_player, soft_off_animation_finished_callback, thread_id);

        anim_player_set_section(anim_player, AnimFilePlayFlagNone, ANIM_FILE_DEFAULT_SECTION);
    });

    bool is_low_power_requested = false;

    while(1) {
        uint32_t flags = furi_thread_flags_wait(
            SoftOffThreadFlagExit | SoftOffThreadFlagAnimationCompleted,
            FuriFlagWaitAny,
            FuriWaitForever);
        furi_check((flags & FuriFlagError) == 0);
        if(flags & SoftOffThreadFlagExit) {
            break;
        }
        if(flags & SoftOffThreadFlagAnimationCompleted) {
            low_power_unlock(low_power);
            is_low_power_requested = true;
        }
    }
    with_gui(gui, { anim_player_free(anim_player); });

    if(is_low_power_requested) {
        low_power_lock(low_power);
    }

    furi_record_close(RECORD_GUI);
    furi_record_close(RECORD_LOADER);
    furi_record_close(RECORD_LOW_POWER);

    return 0;
}
