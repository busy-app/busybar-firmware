#include "js_display_i.h"

#include <stdlib.h>

#include <core/check.h>
#include <core/log.h>
#include <core/memmgr.h>
#include <core/memmgr_heap.h>
#include <core/record.h>
#include <lvgl/src/misc/lv_text_private.h>
#include <storage/storage.h>

#define TAG "JsDisplayText"

// Far wider than any display even in the narrowest font, and bounds the copy of the text
#define JS_DISPLAY_TEXT_SIZE_MAX (1024U)

// The loader keeps the whole file in memory, partly unpacked: 393 KB for the 371 KB "global" font
#define JS_DISPLAY_FONT_LOAD_SIZE_NUMERATOR   (5U)
#define JS_DISPLAY_FONT_LOAD_SIZE_DENOMINATOR (4U)
#define JS_DISPLAY_FONT_HEAP_RESERVE_SIZE     (16UL * 1024UL)

// Only then does LVGL expand glyph bitmaps into rows of exactly box_w coverage values
static_assert(LV_DRAW_BUF_STRIDE_ALIGN == 1);

typedef struct {
    const lv_font_t* font;
    const char* text;
    uint32_t next_index;
    uint32_t next_letter;
    int32_t pen_x;
} JsDisplayTextCursor;

typedef struct {
    uint8_t* data;
    size_t size;
} JsDisplayGlyphCoverage;

typedef struct {
    Raster* raster;
    JsDisplayClip clip;
    const lv_font_t* font;
    int32_t x;
    int32_t y;
    Color color;
    JsDisplayGlyphCoverage coverage;
} JsDisplayTextDrawing;

typedef enum {
    JsDisplayDrawTextArgText,
    JsDisplayDrawTextArgX,
    JsDisplayDrawTextArgY,
    JsDisplayDrawTextArgFont,
    JsDisplayDrawTextArgColor,
    JsDisplayDrawTextArgOpacity,
    JsDisplayDrawTextArgMax,
} JsDisplayDrawTextArg;

typedef struct {
    char* text;
    int32_t x;
    int32_t y;
    FontRegistryNamedFont font_id;
    Color color;
    uint8_t opacity;
} JsDisplayDrawTextArgs;

typedef enum {
    JsDisplayMeasureTextArgText,
    JsDisplayMeasureTextArgFont,
    JsDisplayMeasureTextArgMax,
} JsDisplayMeasureTextArg;

// Fonts

static jerry_value_t js_display_parse_font(jerry_value_t value, FontRegistryNamedFont* out_font) {
    char* name = js_string_to_c_string(value);
    *out_font = (name != NULL) ? font_registry_find_named_font(name) : FontRegistryNamedFontMax;
    free(name);

    return (*out_font != FontRegistryNamedFontMax) ?
               jerry_undefined() :
               jerry_throw_sz(JERRY_ERROR_TYPE, "Unknown font name");
}

static uint64_t js_display_get_font_file_size(const char* path) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    FileInfo file_info = {0};
    const FS_Error error = storage_common_stat(storage, path, &file_info);
    furi_record_close(RECORD_STORAGE);

    // A font without a file is either built into the firmware or fails to load later
    return (error == FSE_OK) ? file_info.size : 0;
}

static bool js_display_has_heap_for_font(uint64_t file_size) {
    const uint64_t load_size =
        file_size * JS_DISPLAY_FONT_LOAD_SIZE_NUMERATOR / JS_DISPLAY_FONT_LOAD_SIZE_DENOMINATOR;

    // The largest single allocation, the glyph bitmaps, is smaller than the file
    return (memmgr_heap_get_max_free_block() >= file_size) &&
           (memmgr_get_free_heap() >= load_size + JS_DISPLAY_FONT_HEAP_RESERVE_SIZE);
}

static jerry_value_t js_display_get_font(
    JsRunnerAppDisplay* display,
    FontRegistryNamedFont font_id,
    const lv_font_t** out_font) {
    jerry_value_t result = jerry_undefined();

    if(display->fonts[font_id] == NULL) {
        const char* path = font_registry_get_named_font_path(font_id);
        const uint64_t file_size = js_display_get_font_file_size(path);
        bool has_heap = js_display_has_heap_for_font(file_size);

        // Images that the application no longer references only free their memory when collected
        if(!has_heap && (display->images_size > 0)) {
            jerry_heap_gc(JERRY_GC_PRESSURE_HIGH);
            has_heap = js_display_has_heap_for_font(file_size);
        }

        if(!has_heap) {
            FURI_LOG_W(TAG, "Not enough memory for font %s of %llu bytes", path, file_size);
            result = jerry_throw_sz(JERRY_ERROR_RANGE, "Not enough memory for the font");
        } else {
            display->fonts[font_id] = font_registry_try_load_font(display->font_registry, path);

            if(display->fonts[font_id] == NULL) {
                FURI_LOG_W(TAG, "Failed to load font %s", path);
                result = jerry_throw_sz(JERRY_ERROR_COMMON, "Failed to load the font");
            }
        }
    }

    *out_font = display->fonts[font_id];
    return result;
}

// Layout

static jerry_value_t js_display_parse_text(jerry_value_t value, char** out_text) {
    jerry_value_t result = jerry_undefined();

    if(!jerry_value_is_string(value)) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Text must be a string");
    } else if(jerry_string_size(value, JERRY_ENCODING_UTF8) > JS_DISPLAY_TEXT_SIZE_MAX) {
        result = jerry_throw_sz(JERRY_ERROR_RANGE, "Text is too long");
    } else {
        *out_text = js_string_to_c_string(value);
    }

    return result;
}

static int32_t js_display_get_font_baseline(const lv_font_t* font) {
    return font->line_height - font->base_line;
}

static bool js_display_is_glyph_placeholder(const lv_font_glyph_dsc_t* glyph) {
    return glyph->resolved_font == NULL;
}

static bool js_display_is_glyph_inked(const lv_font_glyph_dsc_t* glyph) {
    return (glyph->box_w > 0) && (glyph->box_h > 0);
}

// Distance from the top of the line to the top of the glyph bitmap, as LVGL places it
static int32_t
    js_display_get_glyph_bitmap_top(const lv_font_t* font, const lv_font_glyph_dsc_t* glyph) {
    return js_display_get_font_baseline(font) - glyph->box_h - glyph->ofs_y;
}

// Expands the bitmap of the glyph into one coverage value per pixel, if it has one
static bool
    js_display_glyph_coverage_load(JsDisplayGlyphCoverage* instance, lv_font_glyph_dsc_t* glyph) {
    const bool is_bitmap = (glyph->format > LV_FONT_GLYPH_FORMAT_NONE) &&
                           (glyph->format < LV_FONT_GLYPH_FORMAT_IMAGE);
    bool is_loaded = false;

    if(is_bitmap && js_display_is_glyph_inked(glyph) && !js_display_is_glyph_placeholder(glyph)) {
        const size_t size = (size_t)glyph->box_w * glyph->box_h;

        if(size > instance->size) {
            instance->data = realloc(instance->data, size);
            instance->size = size;
        }

        lv_draw_buf_t draw_buf = {.data = instance->data};
        is_loaded = (lv_font_get_glyph_bitmap(glyph, &draw_buf) != NULL);
        lv_font_glyph_release_draw_data(glyph);
    }

    return is_loaded;
}

static void js_display_text_cursor_init(
    JsDisplayTextCursor* instance,
    const lv_font_t* font,
    const char* text) {
    instance->font = font;
    instance->text = text;
    instance->next_index = 0;
    instance->next_letter = lv_text_encoded_next(text, &instance->next_index);
    instance->pen_x = 0;
}

// Skips the characters that LVGL neither draws nor advances over, e.g. control characters
static bool js_display_text_cursor_next(
    JsDisplayTextCursor* instance,
    lv_font_glyph_dsc_t* out_glyph,
    int32_t* out_pen_x) {
    bool has_glyph = false;

    while(!has_glyph && (instance->next_letter != 0)) {
        const uint32_t letter = instance->next_letter;
        instance->next_letter = lv_text_encoded_next(instance->text, &instance->next_index);

        if(!lv_text_is_marker(letter)) {
            lv_font_get_glyph_dsc(instance->font, out_glyph, letter, instance->next_letter);
            *out_pen_x = instance->pen_x;
            instance->pen_x += out_glyph->adv_w;
            has_glyph = true;
        }
    }

    return has_glyph;
}

// Drawing

// Skips the glyphs that the clip leaves out, so that a long scrolled line costs little
static bool js_display_is_block_visible(
    const JsDisplayClip* clip,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height) {
    return (x < clip->right) && (x + width > clip->left) && (y < clip->bottom) &&
           (y + height > clip->top);
}

static void js_display_draw_glyph_bitmap(
    JsDisplayTextDrawing* instance,
    lv_font_glyph_dsc_t* glyph,
    int32_t pen_x) {
    const int32_t x = instance->x + pen_x + glyph->ofs_x;
    const int32_t y = instance->y + js_display_get_glyph_bitmap_top(instance->font, glyph);

    if(js_display_is_block_visible(&instance->clip, x, y, glyph->box_w, glyph->box_h) &&
       js_display_glyph_coverage_load(&instance->coverage, glyph)) {
        raster_fill_mask(
            instance->raster,
            x,
            y,
            glyph->box_w,
            glyph->box_h,
            instance->coverage.data,
            glyph->box_w,
            instance->color);
    }
}

static void js_display_draw_text(JsDisplayTextDrawing* instance, const char* text) {
    JsDisplayTextCursor cursor;
    js_display_text_cursor_init(&cursor, instance->font, text);

    lv_font_glyph_dsc_t glyph;
    int32_t pen_x = 0;

    while(js_display_text_cursor_next(&cursor, &glyph, &pen_x)) {
        const bool is_inked = js_display_is_glyph_inked(&glyph);

        if(is_inked && js_display_is_glyph_placeholder(&glyph)) {
            raster_stroke_rect(
                instance->raster,
                instance->x + pen_x,
                instance->y,
                glyph.adv_w,
                instance->font->line_height,
                instance->color);
        } else if(is_inked) {
            js_display_draw_glyph_bitmap(instance, &glyph, pen_x);
        }
    }
}

static jerry_value_t js_display_parse_draw_text_args(
    const jerry_value_t args[],
    jerry_length_t args_count,
    JsDisplayDrawTextArgs* out_args) {
    jerry_value_t result = jerry_undefined();
    double x = 0;
    double y = 0;

    if(args_count < JsDisplayDrawTextArgOpacity) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Not enough arguments");
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_text(args[JsDisplayDrawTextArgText], &out_args->text);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_coordinate(args[JsDisplayDrawTextArgX], &x);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_coordinate(args[JsDisplayDrawTextArgY], &y);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_font(args[JsDisplayDrawTextArgFont], &out_args->font_id);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_color(args[JsDisplayDrawTextArgColor], &out_args->color);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_opacity(
            JS_ARG_OR_UNDEFINED(JsDisplayDrawTextArgOpacity), &out_args->opacity);
    }

    // The edge limit leaves room for the text to extend past the position
    out_args->x = js_display_snap(x, JS_DISPLAY_EDGE_COORDINATE_MAX);
    out_args->y = js_display_snap(y, JS_DISPLAY_EDGE_COORDINATE_MAX);

    return result;
}

jerry_value_t js_display_draw_text_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    JsDisplaySurfaceObject* object = NULL;
    JsDisplayDrawTextArgs text_args = {0};
    const lv_font_t* font = NULL;

    jerry_value_t result = js_display_get_open_surface(call_info->this_value, &object);

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_draw_text_args(args, args_count, &text_args);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_get_font(&js_display_get_app()->display, text_args.font_id, &font);
    }

    if(!jerry_value_is_exception(result)) {
        JsDisplayTextDrawing drawing = {
            .raster = js_display_surface_object_get_raster(object, false, text_args.opacity),
            .clip = object->clip,
            .font = font,
            .x = text_args.x,
            .y = text_args.y,
            .color = text_args.color,
        };

        js_display_draw_text(&drawing, text_args.text);
        free(drawing.coverage.data);
    }

    free(text_args.text);
    return result;
}

// Measuring

static bool js_display_find_glyph_ink_top(
    JsDisplayGlyphCoverage* coverage,
    const lv_font_t* font,
    lv_font_glyph_dsc_t* glyph,
    int32_t* out_ink_top) {
    bool has_ink = false;

    if(js_display_is_glyph_placeholder(glyph)) {
        has_ink = js_display_is_glyph_inked(glyph);
        *out_ink_top = 0;
    } else if(js_display_glyph_coverage_load(coverage, glyph)) {
        const size_t size = (size_t)glyph->box_w * glyph->box_h;
        size_t index = 0;

        while((index < size) && (coverage->data[index] == 0)) {
            ++index;
        }

        has_ink = (index < size);
        *out_ink_top = js_display_get_glyph_bitmap_top(font, glyph) + index / glyph->box_w;
    }

    return has_ink;
}

static jerry_value_t js_display_text_metrics_create(const lv_font_t* font, const char* text) {
    JsDisplayTextCursor cursor;
    js_display_text_cursor_init(&cursor, font, text);

    JsDisplayGlyphCoverage coverage = {0};
    lv_font_glyph_dsc_t glyph;
    int32_t pen_x = 0;
    bool has_ink = false;
    int32_t ink_top = 0;

    while(js_display_text_cursor_next(&cursor, &glyph, &pen_x)) {
        int32_t glyph_ink_top = 0;

        if(js_display_find_glyph_ink_top(&coverage, font, &glyph, &glyph_ink_top)) {
            ink_top = has_ink ? MIN(ink_top, glyph_ink_top) : glyph_ink_top;
            has_ink = true;
        }
    }

    free(coverage.data);

    jerry_value_t metrics = jerry_object();
    js_set_property(metrics, "width", jerry_number(cursor.pen_x));
    js_set_property(metrics, "height", jerry_number(font->line_height));
    js_set_property(metrics, "baseline", jerry_number(js_display_get_font_baseline(font)));
    js_set_property(metrics, "inkTop", jerry_number(ink_top));

    return metrics;
}

jerry_value_t js_display_measure_text_method_handler(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(call_info);

    char* text = NULL;
    FontRegistryNamedFont font_id = FontRegistryNamedFontMax;
    const lv_font_t* font = NULL;

    jerry_value_t result = jerry_undefined();

    if(args_count < JsDisplayMeasureTextArgMax) {
        result = jerry_throw_sz(JERRY_ERROR_TYPE, "Not enough arguments");
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_text(args[JsDisplayMeasureTextArgText], &text);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_parse_font(args[JsDisplayMeasureTextArgFont], &font_id);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_get_font(&js_display_get_app()->display, font_id, &font);
    }

    if(!jerry_value_is_exception(result)) {
        result = js_display_text_metrics_create(font, text);
    }

    free(text);
    return result;
}
