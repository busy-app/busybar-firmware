#include "../smart_home_settings_i.h"

#include <gui/modules/dialog.h>

#include <api_tokens/api_tokens.h>

typedef enum {
    SceneSubmenuIndexDelete,
    SceneSubmenuIndexCancel,
} SceneSubmenuIndex;

typedef enum {
    SceneCustomEventDeleteClicked = AppEventSceneEventsStart,
    SceneCustomEventCancelClicked,
} SceneCustomEvent;

typedef struct {
    Dialog* dialogs[GuiDisplayIdMax];
} SmartHomeSceneHomeAssistantRevoke;

static const char* const smart_home_scene_home_assistant_revoke_dialog_text[] = {
    [GuiDisplayIdFront] = "Delete this\ntoken?",
    [GuiDisplayIdBack] = "Delete this token? Connected\nservices will lose access.",
};

static void smart_home_scene_home_assistant_revoke_dialog_callback(uint8_t index, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;

    if(index == 0) {
        smart_home_settings_send_custom_event(app, SceneCustomEventDeleteClicked);
    } else if(index == 1) {
        smart_home_settings_send_custom_event(app, SceneCustomEventCancelClicked);
    }
}

static void smart_home_scene_home_assistant_revoke_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistantRevoke* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistantRevoke);

    with_gui(app->gui, {
        widget_set_visible(nav_bar_get_base(app->back_nav_bar), true);

        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            Widget* window = (display == GuiDisplayIdFront) ? app->front_scene_window :
                                                              app->back_scene_window;
            scene->dialogs[display] = dialog_alloc(window);
            bool add_callback = display == GuiDisplayIdBack;

            dialog_set_text(
                scene->dialogs[display],
                smart_home_scene_home_assistant_revoke_dialog_text[display]);
            dialog_set_options(scene->dialogs[display], "Delete", "Cancel");
            if(display == GuiDisplayIdFront) {
                dialog_set_option_colors(
                    scene->dialogs[display],
                    (Color)COLOR_MAKE_HEX(0xED0018),
                    (Color)COLOR_MAKE_HEX(0xFFFFFF));
            }
            if(add_callback) {
                dialog_set_callback(
                    scene->dialogs[display],
                    smart_home_scene_home_assistant_revoke_dialog_callback,
                    app);
            }
        }
    });
}

static void smart_home_scene_home_assistant_revoke_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistantRevoke* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistantRevoke);

    with_gui(app->gui, {
        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            dialog_free(scene->dialogs[display]);
        }
    });
}

static void smart_home_scene_home_assistant_revoke_saved_token(SmartHomeSettings* app) {
    ApiTokens* tokens = furi_record_open(RECORD_API_TOKENS);
    api_tokens_revoke(tokens, furi_string_get_cstr(app->token_short_id));
    furi_record_close(RECORD_API_TOKENS);
}

static bool
    smart_home_scene_home_assistant_revoke_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;

    bool consumed = false;
    if(event->type == SceneManagerEventTypeCustom) {
        if(event->event == SceneCustomEventDeleteClicked) {
            consumed = true;
            smart_home_scene_home_assistant_revoke_saved_token(app);
            with_gui(app->gui, { nav_bar_pop_location(app->back_nav_bar); });
            scene_manager_previous_scene(app->scene_manager);
        } else if(event->event == SceneCustomEventCancelClicked) {
            consumed = true;
            with_gui(app->gui, { nav_bar_pop_location(app->back_nav_bar); });
            scene_manager_previous_scene(app->scene_manager);
        }
    } else if(event->type == SceneManagerEventTypeBack) {
        with_gui(app->gui, { nav_bar_pop_location(app->back_nav_bar); });
        smart_home_settings_exit_if_last(app);
    }

    return consumed;
}

const Scene smart_home_scene_home_assistant_revoke = {
    .enter_callback = smart_home_scene_home_assistant_revoke_on_enter,
    .exit_callback = smart_home_scene_home_assistant_revoke_on_exit,
    .event_callback = smart_home_scene_home_assistant_revoke_on_event,
    .data_size = sizeof(SmartHomeSceneHomeAssistantRevoke),
};
