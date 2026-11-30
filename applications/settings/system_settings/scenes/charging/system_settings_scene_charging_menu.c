#include "../../system_settings.h"
#include <settings_helpers/gui_params.h>

#include <gui/modules/smenu.h>
#include <gui/modules/smenu_item_simple.h>
#include <gui/modules/smenu_item_editable.h>

#include <power/power_service/power.h>

typedef enum {
    SceneEventLimitChanged = AppEventSceneEventsStart,
    SceneEventLearnMore,
} SceneEvent;

typedef struct {
    SMenu* front;
    SMenu* back;

    Power* power;
    uint32_t charge_limit;
} SystemSettingsSceneChargingMenu;

static const char* limit_options[] = {
    "80%",
    "100%",
};

static void system_settings_scene_charging_menu_limit_changed_callback(SMenuItem* item) {
    furi_assert(item);

    SystemSettings* instance = widget_get_context((Widget*)item);
    SystemSettingsSceneChargingMenu* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdChargingMenu);

    bool charge_to_100 = smenu_item_editable_get_value((SMenuItemEditable*)item);
    data->charge_limit = charge_to_100 ? 100 : 80;
    system_settings_send_custom_event(instance, SceneEventLimitChanged);
}

static void system_settings_scene_charging_menu_learn_more_callback(SMenuItem* item) {
    furi_assert(item);

    SystemSettings* instance = widget_get_context((Widget*)item);

    system_settings_send_custom_event(instance, SceneEventLearnMore);
}

static void system_settings_scene_charging_menu_populate_smenu(
    SystemSettings* instance,
    SystemSettingsSceneChargingMenu* data,
    SMenu* menu,
    bool install_handlers) {
    SMenuItemEditable* limit =
        smenu_item_editable_selector_alloc((Widget*)menu, limit_options, COUNT_OF(limit_options));
    bool charge_to_100 = data->charge_limit == 100;
    smenu_item_editable_set_primary_text(limit, "Charge limit");
    smenu_item_editable_set_value(limit, charge_to_100);
    if(install_handlers) {
        smenu_item_set_callback(
            (SMenuItem*)limit, system_settings_scene_charging_menu_limit_changed_callback);
        widget_set_context((Widget*)limit, instance);
    }

    SMenuItemSimple* learn_more = smenu_item_simple_alloc((Widget*)menu);
    smenu_item_simple_set_primary_text(learn_more, "Learn more");
    if(install_handlers) {
        smenu_item_set_callback(
            (SMenuItem*)learn_more, system_settings_scene_charging_menu_learn_more_callback);
        widget_set_context((Widget*)learn_more, instance);
    }
}

static void system_settings_scene_charging_menu_on_enter(void* context) {
    furi_assert(context);

    SystemSettings* instance = context;
    SystemSettingsSceneChargingMenu* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdChargingMenu);

    data->power = furi_record_open(RECORD_POWER);
    data->charge_limit = power_get_charge_limit(data->power);

    with_gui(instance->gui, {
        data->front = smenu_alloc(instance->front_scene_window, true);
        system_settings_scene_charging_menu_populate_smenu(instance, data, data->front, true);

        data->back = smenu_alloc(instance->back_scene_window, false);
        system_settings_scene_charging_menu_populate_smenu(instance, data, data->back, false);

        widget_set_scrollbar_enabled(smenu_get_base(data->front), true);
        widget_set_scrollbar_enabled(smenu_get_base(data->back), true);
    });
}

static void system_settings_scene_charging_menu_on_exit(void* context) {
    furi_assert(context);

    SystemSettings* instance = context;

    SystemSettingsSceneChargingMenu* data =
        scene_manager_get_scene_data(instance->scene_manager, SceneIdChargingMenu);

    with_gui(instance->gui, {
        smenu_free(data->front);
        smenu_free(data->back);
    });

    furi_record_close(RECORD_POWER);
}

static bool
    system_settings_scene_charging_menu_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);

    SystemSettings* instance = context;

    bool consumed = false;
    if(event->type == SceneManagerEventTypeCustom) {
        SystemSettingsSceneChargingMenu* data =
            scene_manager_get_scene_data(instance->scene_manager, SceneIdChargingMenu);

        switch(event->event) {
        case SceneEventLimitChanged:
            power_set_charge_limit(data->power, data->charge_limit);
            consumed = true;
            break;

        case SceneEventLearnMore:
            scene_manager_next_scene(instance->scene_manager, SceneIdChargingInformation);
            consumed = true;
            break;

        default:
            break;
        }
    } else if(event->type == SceneManagerEventTypeBack) {
        system_settings_pop_location(instance);
        scene_manager_previous_scene(instance->scene_manager);
        consumed = true;
    }

    return consumed;
}

const Scene system_settings_scene_charging_menu = {
    .enter_callback = system_settings_scene_charging_menu_on_enter,
    .exit_callback = system_settings_scene_charging_menu_on_exit,
    .event_callback = system_settings_scene_charging_menu_on_event,
    .data_size = sizeof(SystemSettingsSceneChargingMenu),
};
