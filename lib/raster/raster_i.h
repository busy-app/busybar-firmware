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

typedef struct {
    size_t pixel_size;
    RasterEncodeHandler encode;
    RasterFillSpanHandler fill_span;
    RasterPutSpanHandler put_span; /**< Writes 0xRRGGBB colours. */
    RasterPutSpanHandler blend_span; /**< Mixes 0xAARRGGBB colours into the pixels. */
} RasterFormatDescriptor;

/** Pixel format handlers, indexed by RasterFormat. */
extern const RasterFormatDescriptor raster_formats[];
