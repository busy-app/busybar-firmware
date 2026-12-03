#include "../apps_menu_i.h"
#include "apps_menu_scenes.h"

#include <furi_hal_nvm.h>

#include <desktop/desktop.h>
#include <gui/modules/smenu.h>
#include <gui/modules/smenu_item_rich.h>

#include <js_app/js_app_registry.h>
#include <js_app_launcher/js_app_launcher.h>

#include <m-array.h>
#include <toolbox/m_cstr_dup.h>

ARRAY_DEF(AppIdArray, const char*, M_CSTR_DUP_OPLIST)

typedef struct {
    SMenu* front_menu;
    SMenu* back_menu;
    AppIdArray_t app_ids;
} AppsMenuSceneMain;

typedef struct {
    AppsMenuSceneMain* data;
    uint32_t next_item_idx;
} AppsMenuSceneMainContext;

static void apps_menu_scene_main_item_callback(SMenuItem* item) {
    SMenu* menu = smenu_get_from_item(item);
    AppsMenu* instance = widget_get_context(smenu_get_base(menu));

    apps_menu_send_custom_event(instance, smenu_get_selected_item_index(menu));
}

static void app_menu_scene_main_js_app_list_callback(const JsAppInfo* info, void* context) {
    furi_assert(info);
    furi_assert(context);

    AppsMenuSceneMainContext* ctx = context;

    if(ctx->next_item_idx > AppsMenuCustomEventIndexMax) {
        return;
    }

    const JsAppManifestInfo* manifest_info = &info->manifest;

    if(manifest_info->is_debug && !furi_hal_nvm_is_flag_set(FuriHalNvmFlagDebug)) {
        return;
    }

    AppsMenuSceneMain* data = ctx->data;

    const char* app_name = manifest_info->name;
    const JsAppPathInfo* paths = &info->path;

    SMenuItemRich* front_item = smenu_item_rich_alloc(smenu_get_base(data->front_menu));
    smenu_item_rich_set_primary_text(front_item, app_name);
    smenu_item_rich_set_primary_icon(front_item, paths->icon.front);
    smenu_item_rich_set_arrow_enabled(front_item, false);
    smenu_item_set_callback(
        smenu_item_rich_get_base(front_item), apps_menu_scene_main_item_callback);

    SMenuItemRich* back_item = smenu_item_rich_alloc(smenu_get_base(data->back_menu));
    smenu_item_rich_set_primary_text(back_item, app_name);
    smenu_item_rich_set_primary_icon(back_item, paths->icon.back);
    smenu_item_rich_set_arrow_enabled(back_item, false);

    AppIdArray_push_back(data->app_ids, manifest_info->id);

    ++ctx->next_item_idx;
}

static void apps_menu_scene_main_list_apps(AppsMenuSceneMain* data) {
    AppsMenuSceneMainContext ctx = {
        .data = data,
        .next_item_idx = 0,
    };

    js_app_registry_list_apps(app_menu_scene_main_js_app_list_callback, &ctx);
}

static void apps_menu_scene_main_start_app(AppsMenu* instance, uint32_t selection_idx) {
    AppsMenuSceneMain* data =
        scene_manager_get_scene_data(instance->scene_manager, AppsMenuSceneIdMain);

    const char* app_id = *AppIdArray_cget(data->app_ids, selection_idx);

    if(apps_menu_start_application(app_id, AppsMenuModeShowMenu)) {
        apps_menu_set_active_application(&instance->settings, app_id);
    }
}

static void apps_menu_scene_main_on_enter(void* context) {
    furi_assert(context);
    AppsMenu* instance = context;
    AppsMenuSceneMain* data =
        scene_manager_get_scene_data(instance->scene_manager, AppsMenuSceneIdMain);

    with_gui(instance->gui, {
        data->front_menu = smenu_alloc(instance->front_scene_window, false);
        widget_set_context(smenu_get_base(data->front_menu), instance);

        data->back_menu = smenu_alloc(instance->back_scene_window, false);

        AppIdArray_init(data->app_ids);
        apps_menu_scene_main_list_apps(data);

        widget_set_visible(nav_bar_get_base(instance->back_nav_bar), true);
    });

    if(AppIdArray_empty_p(data->app_ids)) {
        scene_manager_next_scene(instance->scene_manager, AppsMenuSceneIdEmpty);
    }
}

static void apps_menu_scene_main_on_exit(void* context) {
    furi_assert(context);
    AppsMenu* instance = context;
    AppsMenuSceneMain* data =
        scene_manager_get_scene_data(instance->scene_manager, AppsMenuSceneIdMain);

    with_gui(instance->gui, {
        smenu_free(data->front_menu);
        smenu_free(data->back_menu);
    });

    AppIdArray_clear(data->app_ids);
}

static bool apps_menu_scene_main_on_event(const SceneManagerEvent* event, void* context) {
    furi_assert(context);

    bool consumed = false;

    AppsMenu* instance = context;

    if(event->type == SceneManagerEventTypeCustom) {
        if(event->event <= AppsMenuCustomEventIndexMax) {
            apps_menu_scene_main_start_app(instance, event->event);
            consumed = true;
        }
    }

    return consumed;
}

const Scene apps_menu_scene_main = {
    .enter_callback = apps_menu_scene_main_on_enter,
    .exit_callback = apps_menu_scene_main_on_exit,
    .event_callback = apps_menu_scene_main_on_event,
    .data_size = sizeof(AppsMenuSceneMain),
};
