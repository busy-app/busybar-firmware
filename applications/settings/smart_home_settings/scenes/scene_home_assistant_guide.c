#include "../smart_home_settings_i.h"
#include "../widgets/qr_link_view.h"

#include <gui/modules/status_view.h>

typedef struct {
    StatusView* front_prompt;
    QrLinkView* back_link_view;
} SmartHomeSceneHomeAssistantGuide;

static void smart_home_scene_home_assistant_guide_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistantGuide* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistantGuide);

    with_gui(app->gui, {
        widget_set_visible(nav_bar_get_base(app->back_nav_bar), false);
        scene->front_prompt = status_view_alloc(app->front_scene_window);
        status_view_set_icon(scene->front_prompt, SHARED_IMG_PATH("info_front_8x8.image"), false);
        status_view_set_primary_text(scene->front_prompt, "Look at back\nscreen");

        GuiLayer* top_layer = gui_get_layer(app->gui, GuiLayerIdSystem);
        Widget* top_back_layer_root = gui_layer_get_root_widget(top_layer, GuiDisplayIdBack);
        scene->back_link_view = qr_link_view_alloc(top_back_layer_root);
        qr_link_view_set_title(scene->back_link_view, "Home Assistant");
        qr_link_view_set_text(scene->back_link_view, "Scan for setup\nguide");
        qr_link_view_set_url(scene->back_link_view, "docs.busy.app");
        qr_link_view_set_qr_url(scene->back_link_view, "https://go.busy.app/docs-home-assistant");
    });
}

static void smart_home_scene_home_assistant_guide_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistantGuide* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistantGuide);

    with_gui(app->gui, {
        widget_set_visible(nav_bar_get_base(app->back_nav_bar), true);
        status_view_free(scene->front_prompt);
        qr_link_view_free(scene->back_link_view);
    });
}

static bool
    smart_home_scene_home_assistant_guide_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;

    bool consumed = false;

    if(event->type == SceneManagerEventTypeBack) {
        with_gui(app->gui, { nav_bar_pop_location(app->back_nav_bar); });
        smart_home_settings_exit_if_last(app);
    }

    return consumed;
}

const Scene smart_home_scene_home_assistant_guide = {
    .enter_callback = smart_home_scene_home_assistant_guide_on_enter,
    .exit_callback = smart_home_scene_home_assistant_guide_on_exit,
    .event_callback = smart_home_scene_home_assistant_guide_on_event,
    .data_size = sizeof(SmartHomeSceneHomeAssistantGuide),
};
