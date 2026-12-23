#include "js_display_image.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <core/check.h>
#include <core/log.h>
#include <core/memmgr.h>
#include <core/memmgr_heap.h>
#include <core/record.h>
#include <lvgl.h>
#include <storage/storage.h>

#define TAG "JsDisplayImage"

#define JS_DISPLAY_IMAGE_PIXEL_SIZE (sizeof(uint32_t))

/* Free heap that must remain after loading an image, so that the system keeps working. */
#define JS_DISPLAY_IMAGE_HEAP_RESERVE_SIZE (16UL * 1024UL)

/* Headers, palette and compression overhead of a file whose decoded image fits in the budget. */
#define JS_DISPLAY_IMAGE_FILE_OVERHEAD_MAX_SIZE (4UL * 1024UL)

/*
 * Peak heap use of decoding a compressed (PNG) image: measured at up to 4.4 times the decoded
 * size, file included, plus about 12 KiB of working memory that even the smallest image needs.
 */
#define JS_DISPLAY_IMAGE_DECODER_PEAK_NUMERATOR   (9U)
#define JS_DISPLAY_IMAGE_DECODER_PEAK_DENOMINATOR (2U)
#define JS_DISPLAY_IMAGE_DECODER_PEAK_EXTRA_SIZE  (12UL * 1024UL)

struct JsDisplayImage {
    Gui* gui;
    uint8_t* file_data; /**< NULL once the decoded pixels no longer refer to it. */
    size_t file_size;
    lv_image_dsc_t source; /**< The file as an in-memory LVGL image source. */
    lv_image_decoder_dsc_t decoder; /**< Owns the decoded pixels while open. */
    bool is_decoder_open;
    size_t width;
    size_t height;
    size_t stride;
};

static const lv_image_decoder_args_t js_display_image_decoder_args = {
    .stride_align = false,
    .premultiply = false,
    // The image owns its pixels: they stay out of the image cache that the GUI shares
    .no_cache = true,
    .use_indexed = false,
    .flush_cache = false,
};

static bool js_display_image_has_heap(uint64_t size) {
    return (memmgr_heap_get_max_free_block() >= size) &&
           (memmgr_get_free_heap() >= size + JS_DISPLAY_IMAGE_HEAP_RESERVE_SIZE);
}

static bool js_display_image_is_encoded(const JsDisplayImage* instance) {
    return instance->source.header.cf == LV_COLOR_FORMAT_RAW_ALPHA;
}

static JsDisplayImageLoadError
    js_display_image_read_file(JsDisplayImage* instance, const char* path, size_t file_size_max) {
    JsDisplayImageLoadError error = JsDisplayImageLoadErrorNone;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);

    do {
        if(!storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING)) {
            FURI_LOG_W(TAG, "Failed to open %s", path);
            error = JsDisplayImageLoadErrorNotFound;
            break;
        }

        const uint64_t file_size = storage_file_size(file);

        if(file_size == 0) {
            FURI_LOG_W(TAG, "Empty file %s", path);
            error = JsDisplayImageLoadErrorFormat;
            break;
        }

        if(file_size > file_size_max) {
            FURI_LOG_W(TAG, "File too large: %llu bytes, %zu allowed", file_size, file_size_max);
            error = JsDisplayImageLoadErrorBudget;
            break;
        }

        if(!js_display_image_has_heap(file_size)) {
            FURI_LOG_W(TAG, "Not enough heap to read %llu bytes", file_size);
            error = JsDisplayImageLoadErrorMemory;
            break;
        }

        instance->file_size = file_size;
        instance->file_data = malloc(file_size);

        if(storage_file_read(file, instance->file_data, file_size) != file_size) {
            FURI_LOG_W(TAG, "Failed to read %s", path);
            error = JsDisplayImageLoadErrorNotFound;
        }
    } while(false);

    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);

    return error;
}

// The binary decoder trusts the header, so it must not promise more data than the file holds
static bool js_display_image_is_binary_valid(const lv_image_header_t* header, size_t data_size) {
    const uint32_t bits_per_pixel = lv_color_format_get_bpp(header->cf);
    const uint64_t stride_min = ((uint64_t)header->w * bits_per_pixel + CHAR_BIT - 1) / CHAR_BIT;
    const uint64_t palette_size =
        (uint64_t)LV_COLOR_INDEXED_PALETTE_SIZE(header->cf) * sizeof(lv_color32_t);
    const uint64_t required_size = palette_size + (uint64_t)header->stride * header->h;

    return ((header->flags & LV_IMAGE_FLAGS_COMPRESSED) == 0) && (bits_per_pixel > 0) &&
           (header->stride >= stride_min) && (required_size <= data_size);
}

// An LVGL binary image is described by its own header; any other file is handed to the
// decoders as raw data, for them to recognise by its content
static JsDisplayImageLoadError js_display_image_describe_source(JsDisplayImage* instance) {
    lv_image_dsc_t* source = &instance->source;
    const bool is_binary = (instance->file_size >= sizeof(lv_image_header_t)) &&
                           (instance->file_data[0] == LV_IMAGE_HEADER_MAGIC);

    JsDisplayImageLoadError error = JsDisplayImageLoadErrorNone;

    if(is_binary) {
        memcpy(&source->header, instance->file_data, sizeof(lv_image_header_t));
        source->data = instance->file_data + sizeof(lv_image_header_t);
        source->data_size = instance->file_size - sizeof(lv_image_header_t);

        if(!js_display_image_is_binary_valid(&source->header, source->data_size)) {
            FURI_LOG_W(TAG, "Invalid binary image: format %u", source->header.cf);
            error = JsDisplayImageLoadErrorFormat;
        }
    } else {
        source->header.magic = LV_IMAGE_HEADER_MAGIC;
        source->header.cf = LV_COLOR_FORMAT_RAW_ALPHA;
        source->data = instance->file_data;
        source->data_size = instance->file_size;
    }

    return error;
}

static JsDisplayImageLoadError js_display_image_check_size(
    const JsDisplayImage* instance,
    const lv_image_header_t* header,
    size_t budget_size) {
    const uint64_t decoded_size = (uint64_t)header->w * header->h * JS_DISPLAY_IMAGE_PIXEL_SIZE;
    const uint64_t peak_size = js_display_image_is_encoded(instance) ?
                                   decoded_size * JS_DISPLAY_IMAGE_DECODER_PEAK_NUMERATOR /
                                           JS_DISPLAY_IMAGE_DECODER_PEAK_DENOMINATOR +
                                       JS_DISPLAY_IMAGE_DECODER_PEAK_EXTRA_SIZE :
                                   decoded_size;

    JsDisplayImageLoadError error = JsDisplayImageLoadErrorNone;

    if(decoded_size == 0) {
        FURI_LOG_W(TAG, "Empty image: %ux%u", header->w, header->h);
        error = JsDisplayImageLoadErrorFormat;
    } else if(decoded_size > budget_size) {
        FURI_LOG_W(TAG, "Image too large: %llu bytes, %zu left", decoded_size, budget_size);
        error = JsDisplayImageLoadErrorBudget;
    } else if(!js_display_image_has_heap(peak_size)) {
        FURI_LOG_W(TAG, "Not enough heap to decode: %llu bytes required", peak_size);
        error = JsDisplayImageLoadErrorMemory;
    }

    return error;
}

static bool js_display_image_is_decoded_valid(const lv_draw_buf_t* decoded) {
    return (decoded != NULL) && (decoded->header.cf == LV_COLOR_FORMAT_ARGB8888) &&
           (decoded->header.w > 0) && (decoded->header.h > 0) &&
           ((decoded->header.stride % JS_DISPLAY_IMAGE_PIXEL_SIZE) == 0) &&
           (((uintptr_t)decoded->data % JS_DISPLAY_IMAGE_PIXEL_SIZE) == 0);
}

static JsDisplayImageLoadError js_display_image_decode(JsDisplayImage* instance) {
    lv_image_decoder_dsc_t* decoder = &instance->decoder;

    with_gui(instance->gui, {
        instance->is_decoder_open =
            lv_image_decoder_open(decoder, &instance->source, &js_display_image_decoder_args) ==
            LV_RESULT_OK;
    });

    JsDisplayImageLoadError error = JsDisplayImageLoadErrorNone;

    if(!instance->is_decoder_open) {
        FURI_LOG_W(TAG, "Failed to decode");
        error = JsDisplayImageLoadErrorFormat;
    } else if(!js_display_image_is_decoded_valid(decoder->decoded)) {
        FURI_LOG_W(TAG, "Unsupported decoded format %u", decoder->decoded->header.cf);
        error = JsDisplayImageLoadErrorFormat;
    } else {
        instance->width = decoder->decoded->header.w;
        instance->height = decoder->decoded->header.h;
        instance->stride = decoder->decoded->header.stride / JS_DISPLAY_IMAGE_PIXEL_SIZE;
    }

    return error;
}

// A binary image that needs no conversion is used in place, so the file must then stay
static void js_display_image_release_file(JsDisplayImage* instance) {
    const uint8_t* pixels = instance->decoder.decoded->data;
    const bool is_in_file = (pixels >= instance->file_data) &&
                            (pixels < instance->file_data + instance->file_size);

    if(!is_in_file) {
        free(instance->file_data);
        instance->file_data = NULL;
        instance->source.data = NULL;
    }
}

JsDisplayImageLoadError js_display_image_load(
    Gui* gui,
    const char* path,
    size_t budget_size,
    JsDisplayImage** out_image) {
    furi_check(gui);
    furi_check(path);
    furi_check(out_image);

    JsDisplayImage* instance = malloc(sizeof(JsDisplayImage));
    instance->gui = gui;

    const size_t file_size_max = budget_size + JS_DISPLAY_IMAGE_FILE_OVERHEAD_MAX_SIZE;
    lv_image_header_t header = {0};
    bool is_header_read = false;

    JsDisplayImageLoadError error = js_display_image_read_file(instance, path, file_size_max);

    if(error == JsDisplayImageLoadErrorNone) {
        error = js_display_image_describe_source(instance);
    }
    if(error == JsDisplayImageLoadErrorNone) {
        with_gui(gui, {
            is_header_read = lv_image_decoder_get_info(&instance->source, &header) == LV_RESULT_OK;
        });
        error = is_header_read ? js_display_image_check_size(instance, &header, budget_size) :
                                 JsDisplayImageLoadErrorFormat;
    }
    if(error == JsDisplayImageLoadErrorNone) {
        error = js_display_image_decode(instance);
    }
    if(error == JsDisplayImageLoadErrorNone) {
        js_display_image_release_file(instance);
        *out_image = instance;
    } else {
        js_display_image_free(instance);
        *out_image = NULL;
    }

    return error;
}

void js_display_image_free(JsDisplayImage* instance) {
    furi_check(instance);

    if(instance->is_decoder_open) {
        with_gui(instance->gui, { lv_image_decoder_close(&instance->decoder); });
    }

    free(instance->file_data);
    free(instance);
}

size_t js_display_image_get_width(const JsDisplayImage* instance) {
    furi_check(instance);
    return instance->width;
}

size_t js_display_image_get_height(const JsDisplayImage* instance) {
    furi_check(instance);
    return instance->height;
}

size_t js_display_image_get_size(const JsDisplayImage* instance) {
    furi_check(instance);
    return instance->width * instance->height * JS_DISPLAY_IMAGE_PIXEL_SIZE;
}

const uint32_t* js_display_image_get_pixels(const JsDisplayImage* instance, size_t* out_stride) {
    furi_check(instance);
    furi_check(out_stride);

    *out_stride = instance->stride;
    return (const uint32_t*)instance->decoder.decoded->data;
}
