#include "js_display_i.h"

#include <math.h>
#include <string.h>

#define JS_DISPLAY_IMAGE_BUDGET_SIZE  (128UL * 1024UL)
#define JS_DISPLAY_APP_ASSETS_PATH    EXT_PATH("user_assets")
#define JS_DISPLAY_STOCK_IMAGE_PREFIX "stock:"
#define JS_DISPLAY_STOCK_IMAGE_FOLDER "shared/"
#define JS_DISPLAY_PATH_SEPARATORS    "/\\"

typedef struct {
    JsDisplayImage* image;
} JsDisplayImageObject;

static void
    js_display_image_object_free_callback(void* native_p, jerry_object_native_info_t* info_p);

static const jerry_object_native_info_t js_display_image_native_info = {
    .free_cb = js_display_image_object_free_callback,
};

// Image objects

typedef struct {
    jerry_error_t type;
    const char* message;
} JsDisplayImageLoadErrorDescriptor;

static const JsDisplayImageLoadErrorDescriptor js_display_image_load_errors[] = {
    [JsDisplayImageLoadErrorNone] = {JERRY_ERROR_COMMON, NULL},
    [JsDisplayImageLoadErrorNotFound] = {JERRY_ERROR_COMMON, "Image file not found"},
    [JsDisplayImageLoadErrorFormat] = {JERRY_ERROR_COMMON, "Unsupported or invalid image file"},
    [JsDisplayImageLoadErrorBudget] = {JERRY_ERROR_RANGE, "Image memory budget exceeded"},
    [JsDisplayImageLoadErrorMemory] = {JERRY_ERROR_RANGE, "Not enough memory for the image"},
};

static_assert(COUNT_OF(js_display_image_load_errors) == JsDisplayImageLoadErrorMax);

static void
    js_display_image_object_free_callback(void* native_p, jerry_object_native_info_t* info_p) {
    UNUSED(info_p);

    JsDisplayImageObject* object = native_p;
    JsRunnerAppDisplay* display = &js_display_get_app()->display;
    const size_t image_size = js_display_image_get_size(object->image);

    furi_assert(display->images_size >= image_size);
    display->images_size -= image_size;

    js_display_image_free(object->image);
    free(object);
}

static jerry_value_t
    js_display_image_object_create(JsRunnerAppDisplay* display, JsDisplayImage* image) {
    JsDisplayImageObject* object = malloc(sizeof(JsDisplayImageObject));
    object->image = image;
    display->images_size += js_display_image_get_size(image);

    jerry_value_t js_object = jerry_object();
    jerry_object_set_native_ptr(js_object, &js_display_image_native_info, object);

    js_set_property(js_object, "width", jerry_number(js_display_image_get_width(image)));
    js_set_property(js_object, "height", jerry_number(js_display_image_get_height(image)));

    return js_object;
}

// The same form as the stock_path property of the display/draw HTTP request, but subdirectories
// are rejected: the HTTP request ignores them, so they could only name a different file
static const char* js_display_get_stock_image_name(const char* stock_path) {
    const size_t folder_len = strlen(JS_DISPLAY_STOCK_IMAGE_FOLDER);
    const char* name = NULL;

    if(strncmp(stock_path, JS_DISPLAY_STOCK_IMAGE_FOLDER, folder_len) == 0) {
        const char* file_name = stock_path + folder_len;
        const bool is_valid =
            (file_name[0] != '\0') &&
            (file_name[strcspn(file_name, JS_DISPLAY_PATH_SEPARATORS)] == '\0') &&
            !path_contains_parent_reference(file_name);
        name = is_valid ? file_name : NULL;
    }

    return name;
}

static bool js_display_is_app_image_path_valid(const char* path) {
    return (path[0] != '\0') && (strchr(JS_DISPLAY_PATH_SEPARATORS, path[0]) == NULL) &&
           !path_contains_parent_reference(path);
}

static jerry_value_t js_display_resolve_image_path(
    const JsRunnerApp* app,
    jerry_value_t value,
    FuriString* out_path) {
    char* path = js_string_to_c_string(value);
    const size_t stock_prefix_len = strlen(JS_DISPLAY_STOCK_IMAGE_PREFIX);

    jerry_value_t result = jerry_undefined();

    if(path == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Path must be a string");
    } else if(strncmp(path, JS_DISPLAY_STOCK_IMAGE_PREFIX, stock_prefix_len) == 0) {
        const char* name = js_display_get_stock_image_name(path + stock_prefix_len);

        if(name != NULL) {
            furi_string_printf(out_path, SHARED_IMG_PATH("%s"), name);
        } else {
            result = jerry_throw_sz(
                JERRY_ERROR_TYPE, "Stock image path must be \"stock:shared/<file name>\"");
        }
    } else if(js_display_is_app_image_path_valid(path)) {
        furi_string_printf(
            out_path, JS_DISPLAY_APP_ASSETS_PATH "/%s/%s", js_runner_app_get_id(app), path);
    } else {
        result = jerry_throw_sz(
            JERRY_ERROR_TYPE, "Path must be relative to the application folder, without \"..\"");
    }

    free(path);
    return result;
}

static JsDisplayImageLoadError js_display_load_image_file(
    JsRunnerAppDisplay* display,
    const char* path,
    JsDisplayImage** out_image) {
    JsDisplayImageLoadError error = js_display_image_load(
        display->gui, path, JS_DISPLAY_IMAGE_BUDGET_SIZE - display->images_size, out_image);

    const bool is_out_of_memory = (error == JsDisplayImageLoadErrorBudget) ||
                                  (error == JsDisplayImageLoadErrorMemory);

    // Images that the application no longer references hold memory that the garbage
    // collector does not know about, so it may not have run yet
    if(is_out_of_memory && (display->images_size > 0)) {
        jerry_heap_gc(JERRY_GC_PRESSURE_HIGH);
        error = js_display_image_load(
            display->gui, path, JS_DISPLAY_IMAGE_BUDGET_SIZE - display->images_size, out_image);
    }

    return error;
}

static jerry_value_t js_display_throw_image_load_error(JsDisplayImageLoadError error) {
    furi_assert((error > JsDisplayImageLoadErrorNone) && (error < JsDisplayImageLoadErrorMax));

    const JsDisplayImageLoadErrorDescriptor* descriptor = &js_display_image_load_errors[error];
    return jerry_throw_sz(descriptor->type, descriptor->message);
}

jerry_value_t js_display_load_image_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(call_info);

    JsRunnerApp* app = js_display_get_app();
    FuriString* path = furi_string_alloc();
    JsDisplayImage* image = NULL;

    jerry_value_t result =
        js_display_resolve_image_path(app, (args_count > 0) ? args[0] : jerry_undefined(), path);

    if(!jerry_value_is_exception(result)) {
        const JsDisplayImageLoadError error =
            js_display_load_image_file(&app->display, furi_string_get_cstr(path), &image);

        result = (error == JsDisplayImageLoadErrorNone) ?
                     js_display_image_object_create(&app->display, image) :
                     js_display_throw_image_load_error(error);
    }

    furi_string_free(path);
    return result;
}

// Image drawing

typedef enum {
    JsDisplayDrawImageArgImage,
    JsDisplayDrawImageArgX,
    JsDisplayDrawImageArgY,
    JsDisplayDrawImageArgOpacity,
    JsDisplayDrawImageArgMax,
} JsDisplayDrawImageArg;

typedef enum {
    JsDisplayDrawImageCropArgImage,
    JsDisplayDrawImageCropArgSourceX,
    JsDisplayDrawImageCropArgSourceY,
    JsDisplayDrawImageCropArgSourceWidth,
    JsDisplayDrawImageCropArgSourceHeight,
    JsDisplayDrawImageCropArgX,
    JsDisplayDrawImageCropArgY,
    JsDisplayDrawImageCropArgWidth,
    JsDisplayDrawImageCropArgHeight,
    JsDisplayDrawImageCropArgOpacity,
    JsDisplayDrawImageCropArgMax,
} JsDisplayDrawImageCropArg;

/** Part of an image and where it lands, in pixels. */
typedef struct {
    int32_t source_x;
    int32_t source_y;
    int32_t width;
    int32_t height;
    int32_t x;
    int32_t y;
} JsDisplayImageBlit;

static jerry_value_t js_display_get_image_object(jerry_value_t value, JsDisplayImage** out_image) {
    const JsDisplayImageObject* object =
        jerry_value_is_object(value) ?
            jerry_object_get_native_ptr(value, &js_display_image_native_info) :
            NULL;

    jerry_value_t result = jerry_undefined();

    if(object == NULL) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Image must be loaded with display.loadImage()");
    } else {
        *out_image = object->image;
    }

    return result;
}

static jerry_value_t js_display_parse_integer(
    jerry_value_t value,
    double min,
    double max,
    const char* range_message,
    int32_t* out_value) {
    double number = 0;
    jerry_value_t result = js_display_parse_coordinate(value, &number);

    if(!jerry_value_is_exception(result)) {
        if((number < min) || (number > max) || (floor(number) != number)) {
            result = jerry_throw_sz(JERRY_ERROR_RANGE, range_message);
        } else {
            *out_value = (int32_t)number;
        }
    }

    return result;
}

// Positions are limited to half of the raster range, like rectangle edges, so that adding the
// offset of a clipped source to them stays within the range
static jerry_value_t js_display_parse_image_position(
    jerry_value_t x_value,
    jerry_value_t y_value,
    JsDisplayImageBlit* out_blit) {
    double x = 0;
    double y = 0;

    jerry_value_t result = js_display_parse_coordinate(x_value, &x);

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_coordinate(y_value, &y);
    }
    if(!jerry_value_is_exception(result)) {
        out_blit->x = js_display_snap(x, JS_DISPLAY_EDGE_COORDINATE_MAX);
        out_blit->y = js_display_snap(y, JS_DISPLAY_EDGE_COORDINATE_MAX);
    }

    return result;
}

static jerry_value_t js_display_parse_image_blit(
    const jerry_value_t args[],
    const JsDisplayImage* image,
    JsDisplayImageBlit* out_blit) {
    out_blit->source_x = 0;
    out_blit->source_y = 0;
    out_blit->width = js_display_image_get_width(image);
    out_blit->height = js_display_image_get_height(image);

    return js_display_parse_image_position(
        args[JsDisplayDrawImageArgX], args[JsDisplayDrawImageArgY], out_blit);
}

static jerry_value_t
    js_display_parse_image_source(const jerry_value_t args[], JsDisplayImageBlit* out_blit) {
    const char* const origin_message = "Source x and y must be integers";
    const char* const size_message = "Source width and height must be non-negative integers";

    jerry_value_t result = js_display_parse_integer(
        args[JsDisplayDrawImageCropArgSourceX],
        -JS_DISPLAY_EDGE_COORDINATE_MAX,
        JS_DISPLAY_EDGE_COORDINATE_MAX,
        origin_message,
        &out_blit->source_x);

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_integer(
            args[JsDisplayDrawImageCropArgSourceY],
            -JS_DISPLAY_EDGE_COORDINATE_MAX,
            JS_DISPLAY_EDGE_COORDINATE_MAX,
            origin_message,
            &out_blit->source_y);
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_integer(
            args[JsDisplayDrawImageCropArgSourceWidth],
            0,
            JS_DISPLAY_POINT_COORDINATE_MAX,
            size_message,
            &out_blit->width);
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_integer(
            args[JsDisplayDrawImageCropArgSourceHeight],
            0,
            JS_DISPLAY_POINT_COORDINATE_MAX,
            size_message,
            &out_blit->height);
    }

    return result;
}

static jerry_value_t
    js_display_check_image_scale(const jerry_value_t args[], const JsDisplayImageBlit* blit) {
    double width = 0;
    double height = 0;

    jerry_value_t result =
        js_display_parse_coordinate(args[JsDisplayDrawImageCropArgWidth], &width);

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_coordinate(args[JsDisplayDrawImageCropArgHeight], &height);
    }
    if(!jerry_value_is_exception(result) && ((width != blit->width) || (height != blit->height))) {
        result = jerry_throw_sz(
            JERRY_ERROR_RANGE, "Scaling is not supported: width and height must match the source");
    }

    return result;
}

static jerry_value_t
    js_display_parse_image_crop_blit(const jerry_value_t args[], JsDisplayImageBlit* out_blit) {
    jerry_value_t result = js_display_parse_image_source(args, out_blit);

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_image_position(
            args[JsDisplayDrawImageCropArgX], args[JsDisplayDrawImageCropArgY], out_blit);
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_check_image_scale(args, out_blit);
    }

    return result;
}

// The part of the source outside of the image is skipped, keeping the rest in place
static void js_display_blit_image(
    Raster* raster,
    const JsDisplayImage* image,
    const JsDisplayImageBlit* blit) {
    const int32_t image_width = js_display_image_get_width(image);
    const int32_t image_height = js_display_image_get_height(image);

    const int32_t left = MAX(blit->source_x, 0);
    const int32_t top = MAX(blit->source_y, 0);
    const int32_t right = MIN(blit->source_x + blit->width, image_width);
    const int32_t bottom = MIN(blit->source_y + blit->height, image_height);

    if((left < right) && (top < bottom)) {
        size_t stride = 0;
        const uint32_t* pixels = js_display_image_get_pixels(image, &stride);

        raster_blend_pixels(
            raster,
            blit->x + (left - blit->source_x),
            blit->y + (top - blit->source_y),
            right - left,
            bottom - top,
            pixels + (size_t)top * stride + (size_t)left,
            stride);
    }
}

jerry_value_t js_display_draw_image_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    // Each form takes an optional opacity after its last argument
    const bool is_whole = (args_count == JsDisplayDrawImageArgOpacity) ||
                          (args_count == JsDisplayDrawImageArgMax);
    const bool is_crop = (args_count == JsDisplayDrawImageCropArgOpacity) ||
                         (args_count == JsDisplayDrawImageCropArgMax);
    const size_t opacity_index = is_crop ? JsDisplayDrawImageCropArgOpacity :
                                           JsDisplayDrawImageArgOpacity;

    JsDisplaySurfaceObject* object = NULL;
    JsDisplayImage* image = NULL;
    JsDisplayImageBlit blit = {0};
    uint8_t opacity = JS_DISPLAY_OPACITY_OPAQUE;

    jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result) && !is_whole && !is_crop) {
        result = jerry_throw_sz(
            JERRY_ERROR_TYPE,
            "drawImage() takes 3 or 9 arguments and an opacity: scaling is not supported");
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_get_image_object(args[JsDisplayDrawImageArgImage], &image);
    }
    if(!jerry_value_is_exception(result)) {
        result = is_crop ? js_display_parse_image_crop_blit(args, &blit) :
                           js_display_parse_image_blit(args, image, &blit);
    }
    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_opacity(JS_ARG_OR_UNDEFINED(opacity_index), &opacity);
    }
    if(!jerry_value_is_exception(result)) {
        Raster* raster = js_display_surface_object_get_raster(object, false, opacity);
        js_display_blit_image(raster, image, &blit);
    }

    return result;
}
