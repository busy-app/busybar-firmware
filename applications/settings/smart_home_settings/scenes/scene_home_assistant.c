#include "../smart_home_settings_i.h"

#include <gui/modules/submenu.h>

#include <api_tokens/api_tokens.h>

typedef enum {
    SceneSubmenuIndexSetupGuide,
    SceneSubmenuIndexManageTokens,
} SceneSubmenuIndex;

typedef enum {
    SceneCustomEventMenuItemClicked = AppEventSceneEventsStart,
} SceneCustomEvent;

typedef struct {
    Submenu* submenus[GuiDisplayIdMax];

    _Atomic size_t menu_idx;
} SmartHomeSceneHomeAssistant;

static void smart_home_scene_home_assistant_submenu_item_callback(uint32_t index, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistant* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistant);

    scene->menu_idx = index;
    smart_home_settings_send_custom_event(app, SceneCustomEventMenuItemClicked);
}

static void smart_home_scene_home_assistant_count_tokens_callback(
    const ApiTokensEntry* entry,
    void* context) {
    UNUSED(entry);
    uint32_t* count = context;
    *count += 1;
}

static uint32_t smart_home_scene_home_assistant_get_api_tokens_count(void) {
    uint32_t api_tokens_count = 0;
    ApiTokens* tokens = furi_record_open(RECORD_API_TOKENS);
    api_tokens_list(
        tokens, smart_home_scene_home_assistant_count_tokens_callback, &api_tokens_count);
    furi_record_close(RECORD_API_TOKENS);
    return api_tokens_count;
}

static void smart_home_scene_home_assistant_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistant* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistant);

    uint32_t api_tokens_count = smart_home_scene_home_assistant_get_api_tokens_count();

    with_gui(app->gui, {
        widget_set_visible(nav_bar_get_base(app->back_nav_bar), true);

        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            Widget* window = (display == GuiDisplayIdFront) ? app->front_scene_window :
                                                              app->back_scene_window;
            scene->submenus[display] = submenu_alloc(window);
            bool add_callback = display == GuiDisplayIdBack;

            submenu_add_item(
                scene->submenus[display],
                "Setup guide",
                NULL,
                SceneSubmenuIndexSetupGuide,
                add_callback ? smart_home_scene_home_assistant_submenu_item_callback : NULL,
                app);

            if(api_tokens_count != 0) {
                submenu_add_item(
                    scene->submenus[display],
                    "Manage tokens",
                    NULL,
                    SceneSubmenuIndexManageTokens,
                    add_callback ? smart_home_scene_home_assistant_submenu_item_callback : NULL,
                    app);
            }

            widget_set_scrollbar_enabled(submenu_get_base(scene->submenus[display]), true);
        }
    });
}

static void smart_home_scene_home_assistant_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistant* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistant);

    with_gui(app->gui, {
        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            submenu_free(scene->submenus[display]);
        }
    });
}

static bool
    smart_home_scene_home_assistant_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;

    bool consumed = false;
    if(event->type == SceneManagerEventTypeCustom) {
        if(event->event == SceneCustomEventMenuItemClicked) {
            SmartHomeSceneHomeAssistant* scene =
                scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistant);

            if(scene->menu_idx == SceneSubmenuIndexSetupGuide) {
                with_gui(app->gui, { nav_bar_push_location(app->back_nav_bar, "GUIDE"); });
                scene_manager_next_scene(app->scene_manager, SceneIdHomeAssistantGuide);
            } else if(scene->menu_idx == SceneSubmenuIndexManageTokens) {
                with_gui(app->gui, { nav_bar_push_location(app->back_nav_bar, "MANAGE TOKENS"); });
                scene_manager_next_scene(app->scene_manager, SceneIdHomeAssistantTokens);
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

const Scene smart_home_scene_home_assistant = {
    .enter_callback = smart_home_scene_home_assistant_on_enter,
    .exit_callback = smart_home_scene_home_assistant_on_exit,
    .event_callback = smart_home_scene_home_assistant_on_event,
    .data_size = sizeof(SmartHomeSceneHomeAssistant),
};
