#include "apps_menu.h"
#include "apps_menu_i.h"
#include "scenes/apps_menu_scenes.h"

#include <storage/storage.h>
#include <js_app_launcher/js_app_launcher.h>

#define TAG "AppsMenu"

#define INPUT_QUEUE_SIZE (8)
#define EVENT_QUEUE_SIZE (8)

#define APPS_MENU_CONTROL_MUTEX_TIMEOUT_MS (1500)

#define APPS_MENU_ACTIVE_APP_NONE ""

static bool apps_menu_thread_signal_callback(uint32_t signal, void* arg, void* context) {
    UNUSED(arg);

    AppsMenu* instance = context;

    switch(signal) {
    case FuriSignalExit:
        furi_event_loop_stop(instance->event_loop);
        return true;

    case FuriSignalAboutToExit:
        apps_menu_send_custom_event(instance, AppsMenuCustomEventAboutToExit);
        return true;

    default:
        return false;
    }
}

static void apps_menu_input_queue_callback(FuriEventLoopObject* object, void* context) {
    UNUSED(object);

    furi_assert(context);

    AppsMenu* instance = context;

    InputEvent event;
    while(furi_message_queue_get(instance->input_queue, &event, 0) == FuriStatusOk) {
        if(event.type == InputTypeShort) {
            if(event.key == InputKeyBack) {
                scene_manager_handle_back_event(instance->scene_manager);
            }
        }
    }
}

static void apps_menu_event_queue_callback(FuriEventLoopObject* object, void* context) {
    UNUSED(object);

    furi_assert(context);

    AppsMenu* instance = context;

    uint32_t event;
    while(furi_message_queue_get(instance->event_queue, &event, 0) == FuriStatusOk) {
        scene_manager_handle_custom_event(instance->scene_manager, event);
    }
}

static bool apps_menu_gui_input_callback(const InputEvent* event, void* context) {
    furi_assert(event);
    furi_assert(context);
    AppsMenu* instance = context;

    bool consumed = false;
    if(event->type == InputTypeShort) {
        if(event->key == InputKeyBack) {
            consumed = true;
        }
    }

    if(consumed) {
        furi_check(
            furi_message_queue_put(instance->input_queue, event, FuriWaitForever) == FuriStatusOk);
    }

    return consumed;
}

static bool apps_menu_control_lock(AppsMenuControl* control) {
    bool is_successful =
        furi_mutex_acquire(control->mutex, furi_ms_to_ticks(APPS_MENU_CONTROL_MUTEX_TIMEOUT_MS)) ==
        FuriStatusOk;

    if(!is_successful) {
        FURI_LOG_W(TAG, "Failed to acquire control lock");
    }

    return is_successful;
}

static void apps_menu_control_unlock(AppsMenuControl* control) {
    furi_check(furi_mutex_release(control->mutex) == FuriStatusOk);
}

static bool apps_menu_has_active_application(const AppsMenuSettings* settings) {
    return strnlen(settings->active_application, sizeof(settings->active_application)) > 0;
}

static void apps_menu_set_active_application(const char* app_id) {
    AppsMenuSettings settings;
    apps_menu_settings_load(&settings);

    strlcpy(settings.active_application, app_id, sizeof(settings.active_application));
    apps_menu_settings_save(&settings);
}

static AppsMenuMode apps_menu_read_startup_state(AppsMenuSettings* settings) {
    AppsMenuControl* control = furi_record_open(RECORD_APPS_MENU_CONTROL);

    AppsMenuMode mode = AppsMenuModeResume;
    memset(settings, 0, sizeof(*settings));

    if(apps_menu_control_lock(control)) {
        mode = control->do_show_menu ? AppsMenuModeShowMenu : AppsMenuModeResume;
        control->do_show_menu = false;

        apps_menu_settings_load(settings);

        apps_menu_control_unlock(control);
    }

    furi_record_close(RECORD_APPS_MENU_CONTROL);

    return mode;
}

static AppsMenu* apps_menu_alloc(void) {
    FuriThread* thread = furi_thread_get_current();

    AppsMenuSettings settings;
    const AppsMenuMode mode = apps_menu_read_startup_state(&settings);

    if(mode == AppsMenuModeResume && apps_menu_has_active_application(&settings)) {
        if(apps_menu_start_application(settings.active_application, AppsMenuModeResume)) {
            return NULL;
        }
    }

    AppsMenu* instance = malloc(sizeof(*instance));

    instance->event_loop = furi_event_loop_alloc();
    instance->input_queue = furi_message_queue_alloc(INPUT_QUEUE_SIZE, sizeof(InputEvent));
    instance->event_queue = furi_message_queue_alloc(EVENT_QUEUE_SIZE, sizeof(uint32_t));
    furi_thread_set_signal_callback(thread, apps_menu_thread_signal_callback, instance);

    instance->scene_manager =
        scene_manager_alloc(apps_menu_scenes, COUNT_OF(apps_menu_scenes), instance);
    instance->gui = furi_record_open(RECORD_GUI);
    instance->desktop = furi_record_open(RECORD_DESKTOP);

    furi_event_loop_subscribe_message_queue(
        instance->event_loop,
        instance->input_queue,
        FuriEventLoopEventIn,
        apps_menu_input_queue_callback,
        instance);

    furi_event_loop_subscribe_message_queue(
        instance->event_loop,
        instance->event_queue,
        FuriEventLoopEventIn,
        apps_menu_event_queue_callback,
        instance);

    with_gui(instance->gui, {
        GuiLayer* layer = gui_get_layer(instance->gui, GuiLayerIdMain);
        gui_layer_add_input_callback(layer, apps_menu_gui_input_callback, instance);

        Widget* front_root = gui_layer_get_root_widget(layer, GuiDisplayIdFront);
        instance->front_scene_window = widget_alloc(front_root);

        Widget* back_root = gui_layer_get_root_widget(layer, GuiDisplayIdBack);
        instance->back_container = flex_layout_alloc(back_root, FlexLayoutTypeColumn);
        flex_layout_set_spacing(instance->back_container, 2);

        instance->back_nav_bar = nav_bar_alloc(flex_layout_get_base(instance->back_container));
        nav_bar_set_header_image(
            instance->back_nav_bar, SHARED_IMG_PATH("apps_menu_back_12x12.image"));
        nav_bar_set_header_text(instance->back_nav_bar, "APPS");
        widget_set_height(nav_bar_get_base(instance->back_nav_bar), 14);
        widget_set_padding(nav_bar_get_base(instance->back_nav_bar), 1, 0, 0, 0);
        widget_set_visible(nav_bar_get_base(instance->back_nav_bar), false);

        instance->back_scene_window = widget_alloc(flex_layout_get_base(instance->back_container));
        flex_layout_set_child_widget_grow(
            instance->back_container, instance->back_scene_window, 1);
    });

    if(mode == AppsMenuModeShowMenu) {
        static const uint32_t scenes[] = {AppsMenuSceneIdStart, AppsMenuSceneIdMain};
        scene_manager_next_scenes(instance->scene_manager, scenes, COUNT_OF(scenes));
    } else {
        scene_manager_next_scene(instance->scene_manager, AppsMenuSceneIdStart);
    }

    return instance;
}

static void apps_menu_free(AppsMenu* instance) {
    FuriThread* thread = furi_thread_get_current();
    scene_manager_free(instance->scene_manager);

    with_gui(instance->gui, {
        GuiLayer* layer = gui_get_layer(instance->gui, GuiLayerIdMain);
        gui_layer_remove_input_callback(layer, apps_menu_gui_input_callback);

        widget_free(instance->front_scene_window);
        flex_layout_free(instance->back_container);
    });

    furi_record_close(RECORD_DESKTOP);
    furi_record_close(RECORD_GUI);

    furi_event_loop_unsubscribe(instance->event_loop, instance->input_queue);
    furi_event_loop_unsubscribe(instance->event_loop, instance->event_queue);

    furi_thread_set_signal_callback(thread, NULL, NULL);
    furi_message_queue_free(instance->input_queue);
    furi_message_queue_free(instance->event_queue);
    furi_event_loop_free(instance->event_loop);

    free(instance);
}

static AppsMenuControl* apps_menu_control_alloc(void) {
    AppsMenuControl* control = malloc(sizeof(AppsMenuControl));

    control->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    control->do_show_menu = false;

    return control;
}

void apps_menu_send_custom_event(AppsMenu* app, uint32_t event) {
    furi_assert(app);
    furi_check(furi_message_queue_put(app->event_queue, &event, FuriWaitForever) == FuriStatusOk);
}

bool apps_menu_start_application(const char* app_id, AppsMenuMode mode) {
    furi_assert(mode < AppsMenuModeMax);

    bool success = false;

    static const JsAppLauncherStartMode mode_table[AppsMenuModeMax] = {
        [AppsMenuModeShowMenu] = JsAppLauncherStartModeShowMenu,
        [AppsMenuModeResume] = JsAppLauncherStartModeResume,
    };

    if(js_app_launcher_start(app_id, mode_table[mode]) == JsAppLauncherStatusOk) {
        success = true;
    }

    return success;
}

void apps_menu_forget_current_app(void) {
    AppsMenuControl* control = furi_record_open(RECORD_APPS_MENU_CONTROL);

    if(apps_menu_control_lock(control)) {
        apps_menu_set_active_application(APPS_MENU_ACTIVE_APP_NONE);
        control->do_show_menu = true;

        apps_menu_control_unlock(control);
    }

    furi_record_close(RECORD_APPS_MENU_CONTROL);
}

void apps_menu_set_current_app(const char* app_id) {
    furi_check(app_id);

    AppsMenuControl* control = furi_record_open(RECORD_APPS_MENU_CONTROL);

    if(apps_menu_control_lock(control)) {
        apps_menu_set_active_application(app_id);
        control->do_show_menu = false;

        apps_menu_control_unlock(control);
    }

    furi_record_close(RECORD_APPS_MENU_CONTROL);
}

int32_t apps_menu_app(void* arg) {
    UNUSED(arg);

    AppsMenu* instance = apps_menu_alloc();

    if(instance) {
        furi_event_loop_run(instance->event_loop);
        apps_menu_free(instance);
    }

    return 0;
}

void apps_menu_on_system_start(void) {
    furi_record_create(RECORD_APPS_MENU_CONTROL, apps_menu_control_alloc());
}
