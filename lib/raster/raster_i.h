#pragma once

#include "raster.h"

#define RASTER_PIXEL_SIZE_MAX (3U)

/** One pixel encoded in the format of a raster, in its first pixel size bytes. */
typedef struct {
    uint8_t bytes[RASTER_PIXEL_SIZE_MAX];
} RasterPixel;

typedef void (*RasterEncodeHandler)(Color color, RasterPixel* out_pixel);
typedef void (*RasterFillSpanHandler)(uint8_t* data, size_t pixels_count, const RasterPixel* pixel);
typedef void (*RasterPutSpanHandler)(uint8_t* data, size_t pixels_count, const uint32_t* colors);
typedef void (*RasterBlendSpanHandler)(
    uint8_t* data,
    size_t pixels_count,
    const uint32_t* colors,
    bool has_alpha,
    uint8_t opacity);

typedef struct {
    size_t pixel_size;
    RasterEncodeHandler encode;
    RasterFillSpanHandler fill_span;
    RasterPutSpanHandler put_span; /**< Writes 0xRRGGBB colours. */
    /** Mixes colours into the pixels by their opacity: the highest byte of 0xAARRGGBB colours, or opaque
     *  0xRRGGBB colours, times the opacity argument. */
    RasterBlendSpanHandler blend_span;
} RasterFormatDescriptor;

/** Mixes two channel values in proportion to alpha (0: destination, 255: source), rounded. */
static inline uint8_t raster_blend_channel(uint8_t source, uint8_t destination, uint8_t alpha) {
    const uint32_t mixed = (uint32_t)source * alpha + (uint32_t)destination * (UINT8_MAX - alpha);
    return (mixed + UINT8_MAX / 2) / UINT8_MAX;
}

/** Multiplies two opacities (0: transparent, 255: opaque), rounded. */
static inline uint8_t raster_scale_alpha(uint8_t alpha, uint8_t opacity) {
    return ((uint32_t)alpha * opacity + UINT8_MAX / 2) / UINT8_MAX;
}

/** Pixel format handlers, indexed by RasterFormat. */
extern const RasterFormatDescriptor raster_formats[];
