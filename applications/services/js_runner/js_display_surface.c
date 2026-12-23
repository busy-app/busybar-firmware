#include "js_display_surface.h"

#include <stdlib.h>

#include <core/check.h>
#include <core/core_defines.h>
#include <core/log.h>
#include <core/memmgr.h>
#include <core/memmgr_heap.h>
#include <gui/modules/image.h>

#define TAG "JsDisplaySurface"

#define JS_DISPLAY_SURFACE_RASTERS_COUNT (2U)

/* Free heap that must remain after allocating a surface, so that the system keeps working. */
#define JS_DISPLAY_SURFACE_HEAP_RESERVE_SIZE (16UL * 1024UL)

typedef struct {
    RasterFormat raster_format;
    ImageColorFormat image_format;
} JsDisplaySurfaceFormat;

struct JsDisplaySurface {
    Gui* gui;
    Image* image;
    ImageColorFormat image_format;
    Raster* front;
    Raster* back;
    bool is_back_stale;
};

static const JsDisplaySurfaceFormat js_display_surface_formats[] = {
    [GuiDisplayIdFront] =
        {
            .raster_format = RasterFormatBGR888,
            .image_format = ImageColorFormatBGR888,
        },
    [GuiDisplayIdBack] =
        {
            .raster_format = RasterFormatL8,
            .image_format = ImageColorFormatL8,
        },
};

static_assert(COUNT_OF(js_display_surface_formats) == GuiDisplayIdMax);

static bool js_display_surface_has_heap_for_rasters(size_t raster_alloc_size) {
    const size_t rasters_size = raster_alloc_size * JS_DISPLAY_SURFACE_RASTERS_COUNT;
    const size_t required_size =
        rasters_size + sizeof(JsDisplaySurface) + JS_DISPLAY_SURFACE_HEAP_RESERVE_SIZE;

    return (memmgr_heap_get_max_free_block() >= rasters_size) &&
           (memmgr_get_free_heap() >= required_size);
}

static Image* js_display_surface_image_alloc(Widget* root) {
    const Color background_color = COLOR_MAKE_HEX(0x000000);

    Image* image = image_alloc(root);
    Widget* image_base = image_get_base(image);

    widget_set_align(image_base, AlignTopLeft);
    widget_set_pos(image_base, 0, 0);
    // An opaque background lets LVGL skip drawing the widgets that the surface covers
    widget_set_background_color(image_base, background_color);

    return image;
}

static void js_display_surface_show_raster(JsDisplaySurface* instance, const Raster* raster) {
    image_set_source_raw_ref(
        instance->image,
        instance->image_format,
        raster_get_width(raster),
        raster_get_height(raster),
        raster_get_data(raster),
        raster_get_data_size(raster));
}

JsDisplaySurface* js_display_surface_alloc(Gui* gui, GuiDisplayId display_id) {
    furi_check(gui);
    furi_check(display_id < GuiDisplayIdMax);

    const JsDisplaySurfaceFormat* format = &js_display_surface_formats[display_id];

    Widget* root = NULL;
    int32_t width = 0;
    int32_t height = 0;

    with_gui(gui, {
        root = gui_layer_get_root_widget(gui_get_layer(gui, GuiLayerIdMain), display_id);
        width = widget_get_width(root);
        height = widget_get_height(root);
    });

    furi_check((width > 0) && (height > 0));

    const size_t raster_alloc_size = raster_get_alloc_size(format->raster_format, width, height);

    JsDisplaySurface* instance = NULL;

    if(js_display_surface_has_heap_for_rasters(raster_alloc_size)) {
        instance = malloc(sizeof(JsDisplaySurface));
        instance->gui = gui;
        instance->image_format = format->image_format;
        instance->front = raster_alloc(format->raster_format, width, height);
        instance->back = raster_alloc(format->raster_format, width, height);
        instance->is_back_stale = true;

        with_gui(gui, {
            instance->image = js_display_surface_image_alloc(root);
            js_display_surface_show_raster(instance, instance->front);
        });
    } else {
        FURI_LOG_W(
            TAG,
            "Not enough heap: %zu bytes per raster required, %zu free, largest block %zu",
            raster_alloc_size,
            memmgr_get_free_heap(),
            memmgr_heap_get_max_free_block());
    }

    return instance;
}

void js_display_surface_free(JsDisplaySurface* instance) {
    furi_check(instance);

    with_gui(instance->gui, { image_free(instance->image); });

    raster_free(instance->back);
    raster_free(instance->front);
    free(instance);
}

size_t js_display_surface_get_width(const JsDisplaySurface* instance) {
    furi_check(instance);
    return raster_get_width(instance->back);
}

size_t js_display_surface_get_height(const JsDisplaySurface* instance) {
    furi_check(instance);
    return raster_get_height(instance->back);
}

bool js_display_surface_is_covered_by_rect(
    const JsDisplaySurface* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height) {
    furi_check(instance);
    return raster_is_covered_by_rect(instance->back, x, y, width, height);
}

Raster* js_display_surface_get_back_raster(JsDisplaySurface* instance, bool will_overwrite) {
    furi_check(instance);

    if(instance->is_back_stale) {
        if(!will_overwrite) {
            raster_copy(instance->back, instance->front);
        }

        instance->is_back_stale = false;
    }

    return instance->back;
}

void js_display_surface_present(JsDisplaySurface* instance) {
    furi_check(instance);

    if(!instance->is_back_stale) {
        with_gui(instance->gui, { js_display_surface_show_raster(instance, instance->back); });
        gui_request_refresh(instance->gui);

        Raster* presented = instance->back;
        instance->back = instance->front;
        instance->front = presented;
        instance->is_back_stale = true;
    }
}
