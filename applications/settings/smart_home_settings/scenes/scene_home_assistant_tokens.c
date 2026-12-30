#include "../smart_home_settings_i.h"

#include <gui/modules/submenu.h>

#include <api_tokens/api_tokens.h>

#include <m-array.h>

typedef enum {
    SceneCustomEventMenuItemClicked = AppEventSceneEventsStart,
} SceneCustomEvent;

typedef struct {
    FuriString* short_id;
    FuriString* owner;
} SmartHomeSceneHomeAssistantTokensEntry;

static void smart_home_scene_home_assistant_tokens_entry_clear(
    SmartHomeSceneHomeAssistantTokensEntry* entry);

ARRAY_DEF(
    EntryArray,
    SmartHomeSceneHomeAssistantTokensEntry,
    M_OPEXTEND(M_POD_OPLIST, CLEAR(API_2(smart_home_scene_home_assistant_tokens_entry_clear))));

typedef struct {
    Submenu* submenus[GuiDisplayIdMax];

    EntryArray_t entries;
    _Atomic size_t menu_idx;
} SmartHomeSceneHomeAssistantTokens;

static void smart_home_scene_home_assistant_tokens_entry_clear(
    SmartHomeSceneHomeAssistantTokensEntry* entry) {
    furi_string_free(entry->short_id);
    furi_string_free(entry->owner);
}

static void
    smart_home_scene_home_assistant_tokens_submenu_item_callback(uint32_t index, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistantTokens* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistantTokens);

    scene->menu_idx = index;
    smart_home_settings_send_custom_event(app, SceneCustomEventMenuItemClicked);
}

static void smart_home_scene_home_assistant_tokens_list_callback(
    const ApiTokensEntry* token,
    void* context) {
    SmartHomeSceneHomeAssistantTokens* scene = context;
    SmartHomeSceneHomeAssistantTokensEntry entry = {
        .short_id = furi_string_alloc_set(token->short_id),
        .owner = furi_string_alloc_set(token->owner),
    };
    EntryArray_push_back(scene->entries, entry);
}

static void
    smart_home_scene_home_assistant_tokens_init_entries(SmartHomeSceneHomeAssistantTokens* scene) {
    ApiTokens* tokens = furi_record_open(RECORD_API_TOKENS);
    EntryArray_init(scene->entries);
    api_tokens_list(tokens, smart_home_scene_home_assistant_tokens_list_callback, scene);
    furi_record_close(RECORD_API_TOKENS);
}

static void smart_home_scene_home_assistant_tokens_on_enter(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistantTokens* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistantTokens);

    smart_home_scene_home_assistant_tokens_init_entries(scene);

    if(EntryArray_empty_p(scene->entries)) {
        with_gui(app->gui, { nav_bar_pop_location(app->back_nav_bar); });
        scene_manager_previous_scene(app->scene_manager);
        return;
    }

    with_gui(app->gui, {
        widget_set_visible(nav_bar_get_base(app->back_nav_bar), true);

        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            Widget* window = (display == GuiDisplayIdFront) ? app->front_scene_window :
                                                              app->back_scene_window;
            scene->submenus[display] = submenu_alloc(window);

            SubmenuItemCallback callback =
                (display == GuiDisplayIdBack) ?
                    smart_home_scene_home_assistant_tokens_submenu_item_callback :
                    NULL;

            for(size_t i = 0; i != EntryArray_size(scene->entries); ++i) {
                const SmartHomeSceneHomeAssistantTokensEntry* entry =
                    EntryArray_cget(scene->entries, i);
                submenu_add_item(
                    scene->submenus[display],
                    furi_string_get_cstr(entry->owner),
                    NULL,
                    i,
                    callback,
                    app);
            }

            widget_set_scrollbar_enabled(submenu_get_base(scene->submenus[display]), true);
        }
    });
}

static void smart_home_scene_home_assistant_tokens_on_exit(void* context) {
    furi_assert(context);
    SmartHomeSettings* app = context;
    SmartHomeSceneHomeAssistantTokens* scene =
        scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistantTokens);

    with_gui(app->gui, {
        for(GuiDisplayId display = 0; display < GuiDisplayIdMax; display++) {
            if(scene->submenus[display]) {
                submenu_free(scene->submenus[display]);
                scene->submenus[display] = NULL;
            }
        }
    });
    EntryArray_clear(scene->entries);
}

static bool
    smart_home_scene_home_assistant_tokens_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);

    SmartHomeSettings* app = context;

    bool consumed = false;
    if(event->type == SceneManagerEventTypeCustom) {
        if(event->event == SceneCustomEventMenuItemClicked) {
            SmartHomeSceneHomeAssistantTokens* scene =
                scene_manager_get_scene_data(app->scene_manager, SceneIdHomeAssistantTokens);

            const SmartHomeSceneHomeAssistantTokensEntry* entry =
                EntryArray_cget(scene->entries, scene->menu_idx);
            if(app->token_short_id) {
                furi_string_set(app->token_short_id, entry->short_id);
            } else {
                app->token_short_id = furi_string_alloc_set(entry->short_id);
            }
            with_gui(app->gui, {
                nav_bar_push_location(app->back_nav_bar, furi_string_get_cstr(entry->owner));
            });
            scene_manager_next_scene(app->scene_manager, SceneIdHomeAssistantRevoke);

            consumed = true;
        }

    } else if(event->type == SceneManagerEventTypeBack) {
        with_gui(app->gui, { nav_bar_pop_location(app->back_nav_bar); });
        smart_home_settings_exit_if_last(app);
    }

    return consumed;
}

const Scene smart_home_scene_home_assistant_tokens = {
    .enter_callback = smart_home_scene_home_assistant_tokens_on_enter,
    .exit_callback = smart_home_scene_home_assistant_tokens_on_exit,
    .event_callback = smart_home_scene_home_assistant_tokens_on_event,
    .data_size = sizeof(SmartHomeSceneHomeAssistantTokens),
};
