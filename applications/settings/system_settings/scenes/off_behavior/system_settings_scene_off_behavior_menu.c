#include "../../system_settings.h"
#include <settings_helpers/gui_params.h>

#include <gui/modules/smenu.h>
#include <gui/modules/smenu_item_simple.h>
#include <gui/modules/smenu_item_editable.h>

#include <furi_hal_nvm.h>

#define MIN_TO_MS(s)  ((s) * 60 * 1000)
#define MS_TO_MIN(ms) ((ms) / 1000 / 60)

#define DELAY_MIN_MINUTES                  5
#define DELAY_MIN_MINUTES_IF_DEBUG_ENABLED 0
#define DELAY_MAX_MINUTES                  MS_TO_MIN(LOW_POWER_SLEEP_HOLDOFF_MAX_MS)
#define DELAY_STEP_MINUTES                 5

typedef enum {
    SceneEventModeChanged = AppEventSceneEventsStart,
    SceneEventDelayChanged,
    SceneEventLearnMore,
} SceneEvent;

typedef struct {
    SMenu* list;
    SMenuItemEditable* mode;
    SMenuItemEditable* delay;
    SMenuItemSimple* information;
} SMenuContainer;

typedef struct {
    SMenuContainer front_container;
    SMenuContainer back_container;
    LowPowerSleepSettings settings;
} SystemSettingsSceneOffBehaviorMenu;

static const char* sleep_mode_names[] = {
    [LowPowerModeSleepAfterHoldoff] = "Power off",
    [LowPowerModeDisabled] = "Screen off",
};

static void system_settings_scene_off_behavior_menu_filter_items(
    SystemSettingsSceneOffBehaviorMenu* data) {
    const bool show_delay = (data->settings.mode == LowPowerModeSleepAfterHoldoff);

    widget_set_visible((Widget*)data->front_container.delay, show_delay);
    widget_set_visible((Widget*)data->back_container.delay, show_delay);
}

static void system_settings_scene_off_behavior_menu_mode_changed_callback(SMenuItem* item) {
    furi_assert(item);

    SystemSettings* instance = widget_get_context((Widget*)item);
    SystemSettingsSceneOffBehaviorMenu* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdOffBehavior);

    SMenuItemEditable* specific_item = (SMenuItemEditable*)item;
    data->settings.mode = smenu_item_editable_get_value(specific_item);
    system_settings_scene_off_behavior_menu_filter_items(data);
    system_settings_send_custom_event(instance, SceneEventModeChanged);
}

static void system_settings_scene_off_behavior_menu_delay_changed_callback(SMenuItem* item) {
    furi_assert(item);

    SystemSettings* instance = widget_get_context((Widget*)item);
    SystemSettingsSceneOffBehaviorMenu* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdOffBehavior);

    SMenuItemEditable* specific_item = (SMenuItemEditable*)item;
    data->settings.holdoff_duration = MIN_TO_MS(smenu_item_editable_get_value(specific_item));
    system_settings_send_custom_event(instance, SceneEventDelayChanged);
}

static void system_settings_scene_off_behavior_menu_learn_more_callback(SMenuItem* item) {
    furi_assert(item);

    SystemSettings* instance = widget_get_context((Widget*)item);
    system_settings_send_custom_event(instance, SceneEventLearnMore);
}

static void system_settings_scene_off_behavior_menu_fill_smenu(
    SystemSettings* instance,
    SMenuContainer* container,
    bool do_set_callbacks) {
    SystemSettingsSceneOffBehaviorMenu* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdOffBehavior);

    container->mode = smenu_item_editable_selector_alloc(
        (Widget*)container->list, sleep_mode_names, COUNT_OF(sleep_mode_names));
    smenu_item_editable_set_primary_text(container->mode, "Mode");
    smenu_item_editable_set_value(container->mode, data->settings.mode);
    if(do_set_callbacks) {
        smenu_item_set_callback(
            smenu_item_editable_get_base(container->mode),
            system_settings_scene_off_behavior_menu_mode_changed_callback);
        widget_set_context((Widget*)container->mode, instance);
    }

    int32_t min_minutes = furi_hal_nvm_is_flag_set(FuriHalNvmFlagDebug) ?
                              DELAY_MIN_MINUTES_IF_DEBUG_ENABLED :
                              DELAY_MIN_MINUTES;

    container->delay = smenu_item_editable_timebox_alloc(
        (Widget*)container->list, min_minutes, DELAY_MAX_MINUTES, DELAY_STEP_MINUTES);
    smenu_item_editable_set_primary_text(container->delay, "Power off in");
    smenu_item_editable_set_value(container->delay, MS_TO_MIN(data->settings.holdoff_duration));
    if(do_set_callbacks) {
        smenu_item_set_callback(
            smenu_item_editable_get_base(container->delay),
            system_settings_scene_off_behavior_menu_delay_changed_callback);
        widget_set_context((Widget*)container->delay, instance);
    }

    container->information = smenu_item_simple_alloc((Widget*)container->list);
    smenu_item_simple_set_primary_text(container->information, "Learn more");
    if(do_set_callbacks) {
        smenu_item_set_callback(
            smenu_item_simple_get_base(container->information),
            system_settings_scene_off_behavior_menu_learn_more_callback);
        widget_set_context((Widget*)container->information, instance);
    }
}

static void system_settings_scene_off_behavior_menu_on_enter(void* context) {
    furi_assert(context);

    SystemSettings* instance = context;
    SystemSettingsSceneOffBehaviorMenu* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdOffBehavior);

    if(low_power_get_sleep_settings(instance->low_power, &data->settings) != LowPowerStatusOk) {
        memset(&data->settings, 0, sizeof(data->settings));
        FURI_LOG_E(TAG, "Failed to get sleep settings");
    }

    with_gui(instance->gui, {
        data->front_container.list = smenu_alloc(instance->front_scene_window, true);
        system_settings_scene_off_behavior_menu_fill_smenu(instance, &data->front_container, true);

        // The timebox clamps the delay to its range in whole minutes: save what it shows
        data->settings.holdoff_duration =
            MIN_TO_MS(smenu_item_editable_get_value(data->front_container.delay));

        data->back_container.list = smenu_alloc(instance->back_scene_window, false);
        system_settings_scene_off_behavior_menu_fill_smenu(instance, &data->back_container, false);

        system_settings_scene_off_behavior_menu_filter_items(data);

        widget_set_scrollbar_enabled(smenu_get_base(data->front_container.list), true);
        widget_set_scrollbar_enabled(smenu_get_base(data->back_container.list), true);
    });
}

static void system_settings_scene_off_behavior_menu_on_exit(void* context) {
    furi_assert(context);

    SystemSettings* instance = context;

    SystemSettingsSceneOffBehaviorMenu* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdOffBehavior);

    with_gui(instance->gui, {
        smenu_free(data->front_container.list);
        smenu_free(data->back_container.list);
    });
}

static bool system_settings_scene_off_behavior_menu_on_event(
    const SceneManagerEvent* event,
    void* context) {
    furi_assert(context);

    SystemSettings* instance = context;

    bool consumed = false;

    if(event->type == SceneManagerEventTypeCustom) {
        const uint32_t custom_event = event->event;

        SystemSettingsSceneOffBehaviorMenu* data =
            scene_manager_get_scene_data(instance->scene_manager, SceneIdOffBehavior);

        if(custom_event == SceneEventModeChanged || custom_event == SceneEventDelayChanged) {
            if(low_power_set_sleep_settings(instance->low_power, &data->settings) !=
               LowPowerStatusOk) {
                FURI_LOG_E(TAG, "Failed to set sleep settings");
            }
        } else if(custom_event == SceneEventLearnMore) {
            scene_manager_next_scene(instance->scene_manager, SceneIdOffBehaviorInformation);
        }

        consumed = true;

    } else if(event->type == SceneManagerEventTypeBack) {
        system_settings_pop_location(instance);
        consumed = scene_manager_previous_scene(instance->scene_manager);
    }

    return consumed;
}

const Scene system_settings_scene_off_behavior_menu = {
    .enter_callback = system_settings_scene_off_behavior_menu_on_enter,
    .exit_callback = system_settings_scene_off_behavior_menu_on_exit,
    .event_callback = system_settings_scene_off_behavior_menu_on_event,
    .data_size = sizeof(SystemSettingsSceneOffBehaviorMenu),
};
