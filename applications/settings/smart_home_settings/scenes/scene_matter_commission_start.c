#include "../smart_home_settings_i.h"

#include <gui/modules/status_view.h>

typedef struct {
    StatusView* statuses[GuiDisplayIdMax];
} SmartHomeSceneMatterCommissionStart;

static void smart_home_scene_matter_commission_start_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneMatterCommissionStart* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMatterCommissionStart);

    Widget* const windows[GuiDisplayIdMax] = {
        [GuiDisplayIdFront] = app->front_scene_window,
        [GuiDisplayIdBack] = app->back_scene_window,
    };

    static const char* const anims[GuiDisplayIdMax] = {
        [GuiDisplayIdFront] = SHARED_ANIM_PATH("spinner_front_8x8.anim"),
        [GuiDisplayIdBack] = SHARED_ANIM_PATH("spinner_back_16x16.anim"),
    };

    with_gui(app->gui, {
        for(GuiDisplayId disp = 0; disp < GuiDisplayIdMax; disp++) {
            scene->statuses[disp] = status_view_alloc(windows[disp]);
            status_view_set_icon(scene->statuses[disp], anims[disp], true);
            status_view_set_primary_text(scene->statuses[disp], "Connecting...");
        }

        status_view_set_auxiliary_text(
            scene->statuses[GuiDisplayIdBack], "Might take a few minutes");
    });
}

static void smart_home_scene_matter_commission_start_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneMatterCommissionStart* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMatterCommissionStart);

    with_gui(app->gui, {
        for(GuiDisplayId disp = 0; disp < GuiDisplayIdMax; disp++) {
            status_view_free(scene->statuses[disp]);
        }
    });

    smart_home_settings_acknowledge_status(app->status_ack);
}

static bool smart_home_scene_matter_commission_start_on_event(
    const SceneManagerEvent* event,
    void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;
    UNUSED(app);

    bool consumed = false;
    if(event->type == SceneManagerEventTypeBack) {
        consumed = true;
    }

    return consumed;
}

const Scene smart_home_scene_matter_commission_start = {
    .enter_callback = smart_home_scene_matter_commission_start_on_enter,
    .exit_callback = smart_home_scene_matter_commission_start_on_exit,
    .event_callback = smart_home_scene_matter_commission_start_on_event,
    .data_size = sizeof(SmartHomeSceneMatterCommissionStart),
};
