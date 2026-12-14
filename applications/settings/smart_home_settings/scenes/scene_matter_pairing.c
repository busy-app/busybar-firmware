#include "../smart_home_settings_i.h"
#include "../widgets/matter_code_view.h"

#include <gui/modules/status_view.h>

#include <matter/matter.h>

#define STATUS_LIGHTS_COLOR ((Color)COLOR_MAKE_RGB(0xFF, 0xFF, 0xFF))

typedef struct {
    bool ui_initialized;

    StatusView* front_prompt;
    MatterCodeView* back_codes;
} SmartHomeSceneMatterPairing;

static void smart_home_scene_matter_pairing_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneMatterPairing* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMatterPairing);

    scene->ui_initialized = false;
    if(!smart_home_settings_check_wifi_connectivity(app)) return;

    MatterCommissioningInfo info;
    const MatterStatus status = matter_enable_commissioning(app->matter, &info);

    if(status != MatterStatusOk) {
        scene_manager_replace_current_scene(app->scene_manager, SceneIdWrecked);
        return;
    }

    with_gui(app->gui, {
        scene->front_prompt = status_view_alloc(app->front_scene_window);
        status_view_set_icon(scene->front_prompt, SHARED_IMG_PATH("info_front_8x8.image"), false);
        status_view_set_primary_text(scene->front_prompt, "Look at back\nscreen");

        GuiLayer* top_layer = gui_get_layer(app->gui, GuiLayerIdSystem);
        Widget* top_back_layer_root = gui_layer_get_root_widget(top_layer, GuiDisplayIdBack);
        scene->back_codes = matter_code_view_alloc(top_back_layer_root);
        matter_code_view_set_codes(scene->back_codes, info.qr_code, info.manual_code);
    });

    brightness_control_set_brightness_override(
        app->brightness_control, BrightnessControlModuleStatusLights, BRIGHTNESS_MAX);
    status_lights_run_preset(app->status_lights, StatusLightsPresetBlink, STATUS_LIGHTS_COLOR);

    scene->ui_initialized = true;
}

static void smart_home_scene_matter_pairing_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneMatterPairing* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMatterPairing);

    if(!scene->ui_initialized) return;

    with_gui(app->gui, {
        status_view_free(scene->front_prompt);
        matter_code_view_free(scene->back_codes);
    });

    status_lights_run_preset(app->status_lights, StatusLightsPresetOff, (Color){});
    brightness_control_reset_brightness_override(
        app->brightness_control, BrightnessControlModuleStatusLights);
}

static bool
    smart_home_scene_matter_pairing_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;

    bool consumed = false;

    if(event->type == SceneManagerEventTypeBack) {
        smart_home_settings_exit_if_last(app);
    }

    return consumed;
}

const Scene smart_home_scene_pairing = {
    .enter_callback = smart_home_scene_matter_pairing_on_enter,
    .exit_callback = smart_home_scene_matter_pairing_on_exit,
    .event_callback = smart_home_scene_matter_pairing_on_event,
    .data_size = sizeof(SmartHomeSceneMatterPairing),
};
