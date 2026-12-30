#include "../../system_settings.h"

#include <gui/modules/submenu.h>

typedef enum {
    SceneEventShutDown = AppEventSceneEventsStart,
    SceneEventRestart,
    SceneEventChargeLimit,
    SceneEventInfo,
} SceneEvent;

typedef struct {
    Submenu* front_menu;
    Submenu* back_menu;
    uint32_t menu_index;
} SettingsSceneSystem;

static void system_settings_scene_power_menu_menu_item_callback(uint32_t index, void* context) {
    system_settings_send_custom_event(context, index);
}

static void system_settings_scene_power_menu_on_enter(void* context) {
    furi_assert(context);

    SystemSettings* instance = context;
    SettingsSceneSystem* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdPowerMenu);

    with_gui(instance->gui, {
        data->front_menu = submenu_alloc(instance->front_scene_window);
        submenu_add_item(
            data->front_menu,
            "Shut down",
            NULL,
            SceneEventShutDown,
            system_settings_scene_power_menu_menu_item_callback,
            instance);
        submenu_add_item(
            data->front_menu,
            "Restart device",
            NULL,
            SceneEventRestart,
            system_settings_scene_power_menu_menu_item_callback,
            instance);
        submenu_add_item(
            data->front_menu,
            "Charge limit",
            NULL,
            SceneEventChargeLimit,
            system_settings_scene_power_menu_menu_item_callback,
            instance);
        submenu_add_item(
            data->front_menu,
            "Info",
            NULL,
            SceneEventInfo,
            system_settings_scene_power_menu_menu_item_callback,
            instance);
        submenu_set_selected_item_index(data->front_menu, data->menu_index);

        data->back_menu = submenu_alloc(instance->back_scene_window);
        submenu_add_item(data->back_menu, "Shut down", NULL, SceneEventShutDown, NULL, instance);
        submenu_add_item(
            data->back_menu, "Restart device", NULL, SceneEventRestart, NULL, instance);
        submenu_add_item(
            data->back_menu, "Charge limit", NULL, SceneEventChargeLimit, NULL, instance);
        submenu_add_item(data->back_menu, "Info", NULL, SceneEventInfo, NULL, instance);
        submenu_set_selected_item_index(data->back_menu, data->menu_index);

        widget_set_scrollbar_enabled(submenu_get_base(data->front_menu), true);
        widget_set_scrollbar_enabled(submenu_get_base(data->back_menu), true);
    });
}

static void system_settings_scene_power_menu_on_exit(void* context) {
    furi_assert(context);

    SystemSettings* instance = context;
    SettingsSceneSystem* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdPowerMenu);

    with_gui(instance->gui, {
        submenu_free(data->front_menu);
        submenu_free(data->back_menu);
    });
}

static bool
    system_settings_scene_power_menu_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);

    SystemSettings* instance = context;
    SettingsSceneSystem* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdPowerMenu);

    bool consumed = false;
    if(event->type == SceneManagerEventTypeCustom) {
        if(event->event == SceneEventShutDown) {
            bool is_usb_connected = power_is_usb_connected(instance->power);
            system_settings_push_location(instance, "SHUT DOWN");
            if(is_usb_connected) {
                scene_manager_next_scene(instance->scene_manager, SceneIdPowerUnplugUsb);
            } else {
                scene_manager_next_scene(instance->scene_manager, SceneIdPowerShutDownConfirm);
            }
            consumed = true;
        } else if(event->event == SceneEventRestart) {
            system_settings_push_location(instance, "RESTART");
            scene_manager_next_scene(instance->scene_manager, SceneIdPowerRestartConfirm);
            consumed = true;
        } else if(event->event == SceneEventChargeLimit) {
            system_settings_push_location(instance, "CHARGE LIMIT");
            scene_manager_next_scene(instance->scene_manager, SceneIdChargingMenu);
            consumed = true;
        } else if(event->event == SceneEventInfo) {
            system_settings_push_location(instance, "INFO");
            scene_manager_next_scene(instance->scene_manager, SceneIdPowerInfo);
            consumed = true;
        }

        data->menu_index = event->event;
    } else if(event->type == SceneManagerEventTypeBack) {
        system_settings_pop_location(instance);
        data->menu_index = SceneEventShutDown;
        consumed = scene_manager_previous_scene(instance->scene_manager);
    }

    return consumed;
}

const Scene system_settings_scene_power_menu = {
    .enter_callback = system_settings_scene_power_menu_on_enter,
    .exit_callback = system_settings_scene_power_menu_on_exit,
    .event_callback = system_settings_scene_power_menu_on_event,
    .data_size = sizeof(SettingsSceneSystem),
};
