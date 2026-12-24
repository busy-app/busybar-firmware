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

// A clip draws on the surface it was made from while that one is open, and stops with it
JsDisplaySurface* js_display_surface_object_get_surface(const JsDisplaySurfaceObject* object) {
    furi_assert(object);

    const JsDisplaySurfaceObject* surface_object =
        js_display_get_app()->display.surface_objects[object->display_id];
    const bool is_open = (surface_object != NULL) && (surface_object->serial == object->serial) &&
                         !object->is_destroyed;

    return is_open ? surface_object->surface : NULL;
}

jerry_value_t
    js_display_get_open_surface(jerry_value_t this_value, JsDisplaySurfaceObject** out_object) {
    JsDisplaySurfaceObject* object =
        jerry_object_get_native_ptr(this_value, &js_display_surface_native_info);

    jerry_value_t result = jerry_undefined();

    if(object == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Invalid \"this\" value");
    } else if(js_display_surface_object_get_surface(object) == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_COMMON, "Surface is destroyed");
    } else {
        *out_object = object;
    }

    return result;
}

// Drawing that is not opaque mixes with the last frame, so it never lets the surface skip copying it
Raster* js_display_surface_object_get_raster(
    JsDisplaySurfaceObject* object,
    bool will_overwrite,
    uint8_t opacity) {
    JsDisplaySurface* surface = js_display_surface_object_get_surface(object);
    furi_assert(surface);

    const JsDisplayClip* clip = &object->clip;
    const bool is_opaque = (opacity == JS_DISPLAY_OPACITY_OPAQUE);
    Raster* raster = js_display_surface_get_back_raster(surface, will_overwrite && is_opaque);
    raster_set_clip(
        raster, clip->left, clip->top, clip->right - clip->left, clip->bottom - clip->top);
    raster_set_opacity(raster, opacity);

    return raster;
}

// Only then may the surface skip copying the last frame: every pixel of it is about to change
bool js_display_surface_object_is_covered_by_rect(
    const JsDisplaySurfaceObject* object,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height) {
    const JsDisplaySurface* surface = js_display_surface_object_get_surface(object);
    furi_assert(surface);

    const JsDisplayClip* clip = &object->clip;
    const bool is_clip_whole = (clip->left == 0) && (clip->top == 0) &&
                               (clip->right == (int32_t)js_display_surface_get_width(surface)) &&
                               (clip->bottom == (int32_t)js_display_surface_get_height(surface));

    return is_clip_whole && js_display_surface_is_covered_by_rect(surface, x, y, width, height);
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
        js_display_surface_present(js_display_surface_object_get_surface(object));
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
    } else if(object->is_clip) {
        object->is_destroyed = true;
    } else if(object->surface != NULL) {
        JsRunnerApp* app = js_display_get_app();
        js_display_surface_object_close(&app->display, object);
        js_runner_app_stop_if_done_later(app);
    }

    return result;
}

static jerry_value_t js_display_clip_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count);

static const JsDisplayMethod js_display_surface_methods[] = {
    {"clear", js_display_clear_method_handler},
    {"setPixel", js_display_set_pixel_method_handler},
    {"fillRect", js_display_fill_rect_method_handler},
    {"strokeRect", js_display_stroke_rect_method_handler},
    {"fillRoundRect", js_display_fill_round_rect_method_handler},
    {"strokeRoundRect", js_display_stroke_round_rect_method_handler},
    {"fillCircle", js_display_fill_circle_method_handler},
    {"strokeCircle", js_display_stroke_circle_method_handler},
    {"drawLine", js_display_draw_line_method_handler},
    {"putPixels", js_display_put_pixels_method_handler},
    {"drawImage", js_display_draw_image_method_handler},
    {"drawText", js_display_draw_text_method_handler},
    {"clip", js_display_clip_method_handler},
    {"present", js_display_present_method_handler},
    {"destroy", js_display_destroy_method_handler},
};

// The prototype is a JS value: free it while the engine still runs
static void js_display_free_surface_prototype_callback(void* context) {
    JsRunnerAppDisplay* display = context;
    furi_assert(display);

    jerry_value_free(display->surface_prototype);
}

typedef enum {
    JsDisplayClipPropertyX,
    JsDisplayClipPropertyY,
    JsDisplayClipPropertyWidth,
    JsDisplayClipPropertyHeight,
    JsDisplayClipPropertyMax,
} JsDisplayClipProperty;

static jerry_value_t
    js_display_clip_property_get(jerry_value_t this_value, JsDisplayClipProperty property) {
    const JsDisplaySurfaceObject* object =
        jerry_object_get_native_ptr(this_value, &js_display_surface_native_info);

    jerry_value_t result = jerry_undefined();

    if(object != NULL) {
        const JsDisplayClip* clip = &object->clip;
        const int32_t values[] = {
            [JsDisplayClipPropertyX] = clip->left,
            [JsDisplayClipPropertyY] = clip->top,
            [JsDisplayClipPropertyWidth] = clip->right - clip->left,
            [JsDisplayClipPropertyHeight] = clip->bottom - clip->top,
        };
        static_assert(COUNT_OF(values) == JsDisplayClipPropertyMax);

        result = jerry_number(values[property]);
    }

    return result;
}

static jerry_value_t js_display_x_getter_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);
    return js_display_clip_property_get(call_info->this_value, JsDisplayClipPropertyX);
}

static jerry_value_t js_display_y_getter_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);
    return js_display_clip_property_get(call_info->this_value, JsDisplayClipPropertyY);
}

static jerry_value_t js_display_width_getter_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);
    return js_display_clip_property_get(call_info->this_value, JsDisplayClipPropertyWidth);
}

static jerry_value_t js_display_height_getter_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);
    return js_display_clip_property_get(call_info->this_value, JsDisplayClipPropertyHeight);
}

static const JsDisplayMethod js_display_surface_getters[] = {
    {"x", js_display_x_getter_handler},
    {"y", js_display_y_getter_handler},
    {"width", js_display_width_getter_handler},
    {"height", js_display_height_getter_handler},
};

// Made on first use: an application that does not draw keeps the heap that the methods take
static jerry_value_t js_display_get_surface_prototype(void) {
    JsRunnerApp* app = js_display_get_app();

    if(!app->display.has_surface_prototype) {
        jerry_value_t prototype = jerry_object();

        for(size_t i = 0; i < COUNT_OF(js_display_surface_methods); ++i) {
            const JsDisplayMethod* method = &js_display_surface_methods[i];
            js_set_method(prototype, method->name, method->handler);
        }

        for(size_t i = 0; i < COUNT_OF(js_display_surface_getters); ++i) {
            const JsDisplayMethod* getter = &js_display_surface_getters[i];
            js_set_property_getset(prototype, getter->name, getter->handler, NULL);
        }

        app->display.surface_prototype = prototype;
        app->display.has_surface_prototype = true;
        js_runner_defer(app, js_display_free_surface_prototype_callback, &app->display);
    }

    return app->display.surface_prototype;
}

// Takes the ownership of the object. Its methods and properties come from the prototype: a clip is
// often made for a single frame, and setting each of them on it costs more than drawing through it.
static jerry_value_t js_display_surface_object_wrap(JsDisplaySurfaceObject* object) {
    jerry_value_t js_object = jerry_object();
    jerry_object_set_native_ptr(js_object, &js_display_surface_native_info, object);
    jerry_value_free(jerry_object_set_proto(js_object, js_display_get_surface_prototype()));

    return js_object;
}

static jerry_value_t js_display_surface_object_create(
    JsRunnerAppDisplay* display,
    JsDisplaySurface* surface,
    GuiDisplayId display_id) {
    JsDisplaySurfaceObject* object = malloc(sizeof(JsDisplaySurfaceObject));
    object->surface = surface;
    object->display_id = display_id;
    object->serial = ++display->surfaces_created;
    object->clip.right = js_display_surface_get_width(surface);
    object->clip.bottom = js_display_surface_get_height(surface);

    jerry_value_t js_object = js_display_surface_object_wrap(object);

    object->self = jerry_value_copy(js_object);
    display->surface_objects[display_id] = object;

    return js_object;
}

// Within the clip of the object it is made from; an empty clip is moved to its top left corner
static JsDisplayClip js_display_clip_intersect(const JsDisplayClip* clip, const int32_t rect[]) {
    const int32_t left = MIN(rect[0], rect[0] + rect[2]);
    const int32_t top = MIN(rect[1], rect[1] + rect[3]);

    JsDisplayClip intersection = {
        .left = CLAMP(left, clip->right, clip->left),
        .top = CLAMP(top, clip->bottom, clip->top),
        .right = CLAMP(MAX(rect[0], rect[0] + rect[2]), clip->right, clip->left),
        .bottom = CLAMP(MAX(rect[1], rect[1] + rect[3]), clip->bottom, clip->top),
    };

    intersection.right = MAX(intersection.right, intersection.left);
    intersection.bottom = MAX(intersection.bottom, intersection.top);

    return intersection;
}

static jerry_value_t js_display_clip_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    JsDisplaySurfaceObject* object = NULL;
    double values[JS_DISPLAY_RECT_COORDINATES_COUNT] = {0};

    jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result) && (args_count < JS_DISPLAY_RECT_COORDINATES_COUNT)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Not enough arguments");
    }

    for(size_t i = 0; (i < COUNT_OF(values)) && !jerry_value_is_exception(result); ++i) {
        result = js_display_parse_coordinate(args[i], &values[i]);
    }

    if(!jerry_value_is_exception(result)) {
        int32_t rect[JS_DISPLAY_RECT_COORDINATES_COUNT] = {0};
        js_display_snap_rect(values, rect);

        JsDisplaySurfaceObject* clip_object = malloc(sizeof(JsDisplaySurfaceObject));
        clip_object->display_id = object->display_id;
        clip_object->serial = object->serial;
        clip_object->clip = js_display_clip_intersect(&object->clip, rect);
        clip_object->is_clip = true;

        result = js_display_surface_object_wrap(clip_object);
    }

    return result;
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
