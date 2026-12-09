#include "../smart_home_settings_i.h"

#include <gui/modules/submenu.h>

typedef enum {
    SceneSubmenuIndexMatter,
    SceneSubmenuIndexHomeAssistant,
} SceneSubmenuIndex;

typedef enum {
    SceneCustomEventMenuItemClicked = AppEventSceneEventsStart,
} SceneCustomEvent;

typedef struct {
    Submenu* submenus[GuiDisplayIdMax];

    _Atomic size_t menu_idx;
} SmartHomeSettingsSceneMain;

static void smart_home_scene_main_submenu_item_callback(uint32_t index, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;
    SmartHomeSettingsSceneMain* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMain);

    scene->menu_idx = index;
    smart_home_settings_send_custom_event(app, SceneCustomEventMenuItemClicked);
}

static void smart_home_scene_main_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSettingsSceneMain* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMain);

    with_gui(app->gui, {
        widget_set_visible(nav_bar_get_base(app->back_nav_bar), true);

        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            Widget* window = (display == GuiDisplayIdFront) ? app->front_scene_window :
                                                              app->back_scene_window;
            scene->submenus[display] = submenu_alloc(window);
            bool add_callback = display == GuiDisplayIdBack;

            submenu_add_item(
                scene->submenus[display],
                "Connect via Matter",
                NULL,
                SceneSubmenuIndexMatter,
                add_callback ? smart_home_scene_main_submenu_item_callback : NULL,
                app);

            submenu_add_item(
                scene->submenus[display],
                "Home Assistant",
                NULL,
                SceneSubmenuIndexHomeAssistant,
                add_callback ? smart_home_scene_main_submenu_item_callback : NULL,
                app);

            widget_set_scrollbar_enabled(submenu_get_base(scene->submenus[display]), true);
        }
    });
}

static void smart_home_scene_main_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSettingsSceneMain* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdMain);

    with_gui(app->gui, {
        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            submenu_free(scene->submenus[display]);
        }
    });
}

static void smart_home_scene_main_entrer_matter(SmartHomeSettings* app) {
    MatterCommissionedFabrics fabrics;
    if(matter_get_commissioned_fabrics(app->matter, &fabrics) != MatterStatusOk) {
        scene_manager_next_scene(app->scene_manager, SceneIdWrecked);
        return;
    }

    scene_manager_next_scene(app->scene_manager, SceneIdMatter);
    with_gui(app->gui, { nav_bar_push_location(app->back_nav_bar, "MATTER"); });

    if(fabrics.last_status == MatterCommissioningStatusStarted) {
        scene_manager_next_scene(app->scene_manager, SceneIdMatterCommissionStart);
    }

    bool user_seen_current_status = app->status_ack->user_knowledge_timestamp >=
                                    fabrics.last_status_at;

    if(!user_seen_current_status) {
        if(fabrics.last_status == MatterCommissioningStatusComplete) {
            scene_manager_next_scene(app->scene_manager, SceneIdMatterCommissionDone);
        } else if(fabrics.last_status == MatterCommissioningStatusFailed) {
            scene_manager_next_scene(app->scene_manager, SceneIdMatterCommissionFail);
        }
    }
}

static bool smart_home_scene_main_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;

    bool consumed = false;
    if(event->type == SceneManagerEventTypeCustom) {
        if(event->event == SceneCustomEventMenuItemClicked) {
            SmartHomeSettingsSceneMain* scene =
                scene_manager_get_scene_data(app->scene_manager, SceneIdMain);

            if(scene->menu_idx == SceneSubmenuIndexMatter) {
                smart_home_scene_main_entrer_matter(app);
            } else if(scene->menu_idx == SceneSubmenuIndexHomeAssistant) {
                with_gui(app->gui, {
                    nav_bar_push_location(app->back_nav_bar, "HOME ASSISTANT");
                });
                scene_manager_next_scene(app->scene_manager, SceneIdHomeAssistant);
            } else {
                furi_crash();
            }

            consumed = true;
        }
    } else if(event->type == SceneManagerEventTypeBack) {
        smart_home_settings_exit_if_last(app);
    }

    return consumed;
}

const Scene smart_home_scene_main = {
    .enter_callback = smart_home_scene_main_on_enter,
    .exit_callback = smart_home_scene_main_on_exit,
    .event_callback = smart_home_scene_main_on_event,
    .data_size = sizeof(SmartHomeSettingsSceneMain),
};
