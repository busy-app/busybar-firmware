#include "raster_i.h"

#include <limits.h>
#include <string.h>

#include <core/check.h>

#define RASTER_BGR888_PIXEL_SIZE (3U)
#define RASTER_ALPHA_SHIFT       (3U * CHAR_BIT)

static void raster_l8_encode_handler(Color color, RasterPixel* out_pixel) {
    out_pixel->bytes[0] = color_rgb_to_l8(color);
}

static void raster_bgr888_encode_handler(Color color, RasterPixel* out_pixel) {
    out_pixel->bytes[0] = color.b;
    out_pixel->bytes[1] = color.g;
    out_pixel->bytes[2] = color.r;
}

static void
    raster_l8_fill_span_handler(uint8_t* data, size_t pixels_count, const RasterPixel* pixel) {
    memset(data, pixel->bytes[0], pixels_count);
}

static void
    raster_bgr888_fill_span_handler(uint8_t* data, size_t pixels_count, const RasterPixel* pixel) {
    for(size_t i = 0; i < pixels_count; ++i) {
        memcpy(data, pixel->bytes, sizeof(pixel->bytes));
        data += sizeof(pixel->bytes);
    }
}

static Color raster_color_from_hex(uint32_t hex) {
    const Color color = {
        .b = hex & UINT8_MAX,
        .g = (hex >> CHAR_BIT) & UINT8_MAX,
        .r = (hex >> (2 * CHAR_BIT)) & UINT8_MAX,
        .a = UINT8_MAX,
    };

    return color;
}

static void
    raster_l8_put_span_handler(uint8_t* data, size_t pixels_count, const uint32_t* colors) {
    for(size_t i = 0; i < pixels_count; ++i) {
        data[i] = color_rgb_to_l8(raster_color_from_hex(colors[i]));
    }
}

static void
    raster_bgr888_put_span_handler(uint8_t* data, size_t pixels_count, const uint32_t* colors) {
    for(size_t i = 0; i < pixels_count; ++i) {
        const Color color = raster_color_from_hex(colors[i]);
        data[0] = color.b;
        data[1] = color.g;
        data[2] = color.r;
        data += RASTER_BGR888_PIXEL_SIZE;
    }
}

static uint8_t raster_alpha_from_hex(uint32_t hex) {
    return (hex >> RASTER_ALPHA_SHIFT) & UINT8_MAX;
}

static uint8_t raster_get_blend_alpha(uint32_t hex, bool has_alpha, uint8_t opacity) {
    const uint8_t alpha = has_alpha ? raster_alpha_from_hex(hex) : UINT8_MAX;
    return raster_scale_alpha(alpha, opacity);
}

static void raster_l8_blend_span_handler(
    uint8_t* data,
    size_t pixels_count,
    const uint32_t* colors,
    bool has_alpha,
    uint8_t opacity) {
    for(size_t i = 0; i < pixels_count; ++i) {
        const uint8_t alpha = raster_get_blend_alpha(colors[i], has_alpha, opacity);

        if(alpha != 0) {
            const uint8_t luma = color_rgb_to_l8(raster_color_from_hex(colors[i]));
            data[i] = raster_blend_channel(luma, data[i], alpha);
        }
    }
}

static void raster_bgr888_blend_span_handler(
    uint8_t* data,
    size_t pixels_count,
    const uint32_t* colors,
    bool has_alpha,
    uint8_t opacity) {
    for(size_t i = 0; i < pixels_count; ++i) {
        const uint8_t alpha = raster_get_blend_alpha(colors[i], has_alpha, opacity);

        if(alpha != 0) {
            const Color color = raster_color_from_hex(colors[i]);
            data[0] = raster_blend_channel(color.b, data[0], alpha);
            data[1] = raster_blend_channel(color.g, data[1], alpha);
            data[2] = raster_blend_channel(color.r, data[2], alpha);
        }

        data += RASTER_BGR888_PIXEL_SIZE;
    }
}

const RasterFormatDescriptor raster_formats[] = {
    [RasterFormatL8] =
        {
            .pixel_size = 1,
            .encode = raster_l8_encode_handler,
            .fill_span = raster_l8_fill_span_handler,
            .put_span = raster_l8_put_span_handler,
            .blend_span = raster_l8_blend_span_handler,
        },
    [RasterFormatBGR888] =
        {
            .pixel_size = RASTER_BGR888_PIXEL_SIZE,
            .encode = raster_bgr888_encode_handler,
            .fill_span = raster_bgr888_fill_span_handler,
            .put_span = raster_bgr888_put_span_handler,
            .blend_span = raster_bgr888_blend_span_handler,
        },
};

static_assert(COUNT_OF(raster_formats) == RasterFormatMax);
