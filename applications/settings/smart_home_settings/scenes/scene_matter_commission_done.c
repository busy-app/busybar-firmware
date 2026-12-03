#include "../smart_home_settings_i.h"

#include <gui/modules/status_view.h>

typedef struct {
    StatusView* statuses[GuiDisplayIdMax];
} SmartHomeSceneMatterCommissionDone;

static void smart_home_scene_matter_commission_done_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneMatterCommissionDone* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMatterCommissionDone);

    Widget* const windows[GuiDisplayIdMax] = {
        [GuiDisplayIdFront] = app->front_scene_window,
        [GuiDisplayIdBack] = app->back_scene_window,
    };

    static const char* const images[GuiDisplayIdMax] = {
        [GuiDisplayIdFront] = SHARED_IMG_PATH("checkmark_front_8x8.image"),
        [GuiDisplayIdBack] = SHARED_IMG_PATH("checkmark_back_11x11.image"),
    };

    with_gui(app->gui, {
        for(GuiDisplayId disp = 0; disp < GuiDisplayIdMax; disp++) {
            scene->statuses[disp] = status_view_alloc(windows[disp]);
            status_view_set_icon(scene->statuses[disp], images[disp], false);
            status_view_set_primary_text(scene->statuses[disp], "Connected");
        }
    });
}

static void smart_home_scene_matter_commission_done_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneMatterCommissionDone* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMatterCommissionDone);

    with_gui(app->gui, {
        for(GuiDisplayId disp = 0; disp < GuiDisplayIdMax; disp++) {
            status_view_free(scene->statuses[disp]);
        }
    });

    smart_home_settings_acknowledge_status(app->status_ack);
}

static bool smart_home_scene_matter_commission_done_on_event(
    const SceneManagerEvent* event,
    void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;

    bool consumed = false;

    if(event->type == SceneManagerEventTypeBack) {
        if(app->is_pop_location_after_matter_pair) {
            with_gui(app->gui, { nav_bar_pop_location(app->back_nav_bar); });
        }
        smart_home_settings_exit_if_last(app);
    }

    return consumed;
}

const Scene smart_home_scene_matter_commission_done = {
    .enter_callback = smart_home_scene_matter_commission_done_on_enter,
    .exit_callback = smart_home_scene_matter_commission_done_on_exit,
    .event_callback = smart_home_scene_matter_commission_done_on_event,
    .data_size = sizeof(SmartHomeSceneMatterCommissionDone),
};
