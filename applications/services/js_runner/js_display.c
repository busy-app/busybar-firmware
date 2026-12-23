#include "js_display_i.h"

#include <string.h>

#define JS_DISPLAY_OBJECT_NAME "display"

typedef struct {
    const char* name;
    jerry_external_handler_t handler;
} JsDisplayMethod;

static const char* const js_display_names[] = {
    [GuiDisplayIdFront] = "front",
    [GuiDisplayIdBack] = "back",
};

static_assert(COUNT_OF(js_display_names) == GuiDisplayIdMax);

static void
    js_display_surface_object_free_callback(void* native_p, jerry_object_native_info_t* info_p);

static const jerry_object_native_info_t js_display_surface_native_info = {
    .free_cb = js_display_surface_object_free_callback,
};

// Surface objects

JsRunnerApp* js_display_get_app(void) {
    JsRunnerApp* app = js_runner_static_context.app;
    furi_assert(app);
    furi_assert(app->thread == furi_thread_get_current());
    return app;
}

static void
    js_display_surface_object_free_callback(void* native_p, jerry_object_native_info_t* info_p) {
    UNUSED(info_p);

    JsDisplaySurfaceObject* object = native_p;
    furi_assert(object->surface == NULL);
    free(object);
}

static void
    js_display_surface_object_close(JsRunnerAppDisplay* display, JsDisplaySurfaceObject* object) {
    furi_assert(display->surface_objects[object->display_id] == object);

    js_display_surface_free(object->surface);
    object->surface = NULL;
    display->surface_objects[object->display_id] = NULL;

    jerry_value_free(object->self);
}

jerry_value_t
    js_display_get_open_surface(jerry_value_t this_value, JsDisplaySurfaceObject** out_object) {
    JsDisplaySurfaceObject* object =
        jerry_object_get_native_ptr(this_value, &js_display_surface_native_info);

    jerry_value_t result = jerry_undefined();

    if(object == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Invalid \"this\" value");
    } else if(object->surface == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Surface is destroyed");
    } else {
        *out_object = object;
    }

    return result;
}

static jerry_value_t js_display_present_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);

    JsDisplaySurfaceObject* object = NULL;
    const jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result)) {
        js_display_surface_present(object->surface);
    }

    return result;
}

static jerry_value_t js_display_destroy_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);

    JsDisplaySurfaceObject* object =
        jerry_object_get_native_ptr(call_info->this_value, &js_display_surface_native_info);

    jerry_value_t result = jerry_undefined();

    if(object == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Invalid \"this\" value");
    } else if(object->surface != NULL) {
        JsRunnerApp* app = js_display_get_app();
        js_display_surface_object_close(&app->display, object);
        js_runner_app_stop_if_done(app);
    }

    return result;
}

static const JsDisplayMethod js_display_surface_methods[] = {
    {"clear", js_display_clear_method_handler},
    {"setPixel", js_display_set_pixel_method_handler},
    {"fillRect", js_display_fill_rect_method_handler},
    {"strokeRect", js_display_stroke_rect_method_handler},
    {"drawLine", js_display_draw_line_method_handler},
    {"putPixels", js_display_put_pixels_method_handler},
    {"drawImage", js_display_draw_image_method_handler},
    {"drawText", js_display_draw_text_method_handler},
    {"present", js_display_present_method_handler},
    {"destroy", js_display_destroy_method_handler},
};

static jerry_value_t js_display_surface_object_create(
    JsRunnerAppDisplay* display,
    JsDisplaySurface* surface,
    GuiDisplayId display_id) {
    JsDisplaySurfaceObject* object = malloc(sizeof(JsDisplaySurfaceObject));
    object->surface = surface;
    object->display_id = display_id;

    jerry_value_t js_object = jerry_object();
    jerry_object_set_native_ptr(js_object, &js_display_surface_native_info, object);

    for(size_t i = 0; i < COUNT_OF(js_display_surface_methods); ++i) {
        const JsDisplayMethod* method = &js_display_surface_methods[i];
        js_set_method(js_object, method->name, method->handler);
    }

    js_set_property(js_object, "width", jerry_number(js_display_surface_get_width(surface)));
    js_set_property(js_object, "height", jerry_number(js_display_surface_get_height(surface)));

    object->self = jerry_value_copy(js_object);
    display->surface_objects[display_id] = object;

    return js_object;
}

// Display object

static bool js_display_parse_display_id(jerry_value_t value, GuiDisplayId* out_display_id) {
    char* name = js_string_to_c_string(value);
    bool is_found = false;

    for(size_t i = 0; (name != NULL) && (i < COUNT_OF(js_display_names)) && !is_found; ++i) {
        if(strcmp(name, js_display_names[i]) == 0) {
            *out_display_id = i;
            is_found = true;
        }
    }

    free(name);
    return is_found;
}

static jerry_value_t js_display_create_surface_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(call_info);

    JsRunnerApp* app = js_display_get_app();
    JsRunnerAppDisplay* display = &app->display;
    GuiDisplayId display_id = GuiDisplayIdMax;

    jerry_value_t result;

    if((args_count < 1) || !js_display_parse_display_id(args[0], &display_id)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Display must be \"front\" or \"back\"");
    } else if(app->should_terminate) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Application is terminating");
    } else if(display->surface_objects[display_id] != NULL) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Surface is already open on this display");
    } else {
        JsDisplaySurface* surface = js_display_surface_alloc(display->gui, display_id);

        if(surface == NULL) {
            result = jerry_throw_sz(JERRY_ERROR_RANGE, "Not enough memory for a surface");
        } else {
            result = js_display_surface_object_create(display, surface, display_id);
        }
    }

    return result;
}

void js_setup_display(void) {
    jerry_value_t global_obj = jerry_current_realm();
    jerry_value_t display_obj = jerry_object();

    js_set_method(display_obj, "createSurface", js_display_create_surface_method_handler);
    js_set_method(display_obj, "loadImage", js_display_load_image_method_handler);
    js_set_method(display_obj, "measureText", js_display_measure_text_method_handler);
    js_set_property(global_obj, JS_DISPLAY_OBJECT_NAME, display_obj);

    jerry_value_free(global_obj);
}

void js_runner_app_display_init(JsRunnerAppDisplay* instance) {
    furi_assert(instance);

    memset(instance, 0, sizeof(JsRunnerAppDisplay));
    instance->gui = furi_record_open(RECORD_GUI);
    instance->font_registry = furi_record_open(RECORD_FONT_REGISTRY);
}

void js_runner_app_display_abort(JsRunnerAppDisplay* instance) {
    furi_assert(instance);

    for(size_t i = 0; i < COUNT_OF(instance->surface_objects); ++i) {
        if(instance->surface_objects[i] != NULL) {
            js_display_surface_object_close(instance, instance->surface_objects[i]);
        }
    }
}

void js_runner_app_display_deinit(JsRunnerAppDisplay* instance) {
    furi_assert(instance);

    // The app only stops when idle, which requires every surface to be closed
    furi_check(!js_runner_app_display_has_surfaces(instance));
    // Freeing the engine frees every image object
    furi_assert(instance->images_size == 0);

    for(size_t i = 0; i < COUNT_OF(instance->fonts); ++i) {
        if(instance->fonts[i] != NULL) {
            font_registry_unload_font(instance->font_registry, instance->fonts[i]);
        }
    }

    furi_record_close(RECORD_FONT_REGISTRY);
    furi_record_close(RECORD_GUI);
}

bool js_runner_app_display_has_surfaces(const JsRunnerAppDisplay* instance) {
    furi_assert(instance);

    bool has_surfaces = false;

    for(size_t i = 0; i < COUNT_OF(instance->surface_objects); ++i) {
        has_surfaces = has_surfaces || (instance->surface_objects[i] != NULL);
    }

    return has_surfaces;
}
