#include "../smart_home_settings_i.h"

#include <gui/modules/submenu.h>

typedef enum {
    SceneSubmenuIndexPairing,
    SceneSubmenuIndexReset,
} SceneSubmenuIndex;

typedef enum {
    SceneCustomEventMenuItemClicked = AppEventSceneEventsStart,
} SceneCustomEvent;

typedef struct {
    Submenu* submenus[GuiDisplayIdMax];

    bool ui_initialized;
    _Atomic size_t menu_idx;
} SmartHomeSceneMatter;

static void smart_home_scene_matter_submenu_item_callback(uint32_t index, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;
    SmartHomeSceneMatter* scene = scene_manager_get_scene_data(app->scene_manager, SceneIdMatter);

    scene->menu_idx = index;
    smart_home_settings_send_custom_event(app, SceneCustomEventMenuItemClicked);
}

static void smart_home_scene_matter_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneMatter* scene = scene_manager_get_scene_data(app->scene_manager, SceneIdMatter);

    scene->ui_initialized = false;

    MatterCommissionedFabrics fabrics;
    const MatterStatus status = matter_get_commissioned_fabrics(app->matter, &fabrics);

    if(status != MatterStatusOk) {
        scene_manager_next_scene(app->scene_manager, SceneIdWrecked);
        return;
    }

    with_gui(app->gui, {
        widget_set_visible(nav_bar_get_base(app->back_nav_bar), true);

        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            Widget* window = (display == GuiDisplayIdFront) ? app->front_scene_window :
                                                              app->back_scene_window;
            scene->submenus[display] = submenu_alloc(window);
            bool add_callback = display == GuiDisplayIdBack;

            submenu_add_item(
                scene->submenus[display],
                "Get pairing code",
                NULL,
                SceneSubmenuIndexPairing,
                add_callback ? smart_home_scene_matter_submenu_item_callback : NULL,
                app);

            if(fabrics.count != 0) {
                submenu_add_item(
                    scene->submenus[display],
                    "Forget all pairings",
                    NULL,
                    SceneSubmenuIndexReset,
                    add_callback ? smart_home_scene_matter_submenu_item_callback : NULL,
                    app);
            }

            widget_set_scrollbar_enabled(submenu_get_base(scene->submenus[display]), true);
        }
    });

    scene->ui_initialized = true;
}

static void smart_home_scene_matter_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneMatter* scene = scene_manager_get_scene_data(app->scene_manager, SceneIdMatter);

    if(!scene->ui_initialized) return;

    with_gui(app->gui, {
        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            submenu_free(scene->submenus[display]);
        }
    });
}

static bool smart_home_scene_matter_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;

    bool consumed = false;
    if(event->type == SceneManagerEventTypeCustom) {
        if(event->event == SceneCustomEventMenuItemClicked) {
            SmartHomeSceneMatter* scene =
                scene_manager_get_scene_data(app->scene_manager, SceneIdMatter);

            if(scene->menu_idx == SceneSubmenuIndexPairing) {
                scene_manager_next_scene(app->scene_manager, SceneIdMatterPairing);
            } else if(scene->menu_idx == SceneSubmenuIndexReset) {
                matter_factory_reset(app->matter, MatterRebootAutomatically);
            } else {
                furi_crash();
            }

            consumed = true;
        }

    } else if(event->type == SceneManagerEventTypeBack) {
        with_gui(app->gui, { nav_bar_pop_location(app->back_nav_bar); });
        smart_home_settings_exit_if_last(app);
    }

    return consumed;
}

const Scene smart_home_scene_matter = {
    .enter_callback = smart_home_scene_matter_on_enter,
    .exit_callback = smart_home_scene_matter_on_exit,
    .event_callback = smart_home_scene_matter_on_event,
    .data_size = sizeof(SmartHomeSceneMatter),
};
