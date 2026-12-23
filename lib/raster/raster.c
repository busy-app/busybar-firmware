#include "raster.h"

#include <limits.h>
#include <string.h>

#include <core/check.h>

#define RASTER_PIXEL_SIZE_MAX    (3U)
#define RASTER_BGR888_PIXEL_SIZE (3U)
#define RASTER_ALPHA_SHIFT       (3U * CHAR_BIT)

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
    RasterPutSpanHandler put_span;
    RasterPutSpanHandler blend_span;
} RasterFormatDescriptor;

typedef struct {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} RasterBox;

typedef struct {
    int32_t start;
    int32_t step;
    int64_t length;
} RasterLineAxis;

typedef struct {
    RasterLineAxis major;
    RasterLineAxis minor;
    int64_t major_size;
    bool is_steep;
} RasterLine;

struct Raster {
    RasterFormat format;
    size_t width;
    size_t height;
    size_t data_size;
    uint8_t data[];
};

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

static uint8_t raster_blend_channel(uint8_t source, uint8_t destination, uint8_t alpha) {
    const uint32_t mixed = (uint32_t)source * alpha + (uint32_t)destination * (UINT8_MAX - alpha);
    return (mixed + UINT8_MAX / 2) / UINT8_MAX;
}

static void
    raster_l8_blend_span_handler(uint8_t* data, size_t pixels_count, const uint32_t* colors) {
    for(size_t i = 0; i < pixels_count; ++i) {
        const uint8_t alpha = raster_alpha_from_hex(colors[i]);

        if(alpha != 0) {
            const uint8_t luma = color_rgb_to_l8(raster_color_from_hex(colors[i]));
            data[i] = raster_blend_channel(luma, data[i], alpha);
        }
    }
}

static void
    raster_bgr888_blend_span_handler(uint8_t* data, size_t pixels_count, const uint32_t* colors) {
    for(size_t i = 0; i < pixels_count; ++i) {
        const uint8_t alpha = raster_alpha_from_hex(colors[i]);

        if(alpha != 0) {
            const Color color = raster_color_from_hex(colors[i]);
            data[0] = raster_blend_channel(color.b, data[0], alpha);
            data[1] = raster_blend_channel(color.g, data[1], alpha);
            data[2] = raster_blend_channel(color.r, data[2], alpha);
        }

        data += RASTER_BGR888_PIXEL_SIZE;
    }
}

static const RasterFormatDescriptor raster_formats[] = {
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

static void raster_check_coordinate(int32_t value) {
    furi_check((value >= -RASTER_COORDINATE_MAX) && (value <= RASTER_COORDINATE_MAX));
}

static void raster_check_rect(int32_t x, int32_t y, int32_t width, int32_t height) {
    raster_check_coordinate(x);
    raster_check_coordinate(y);
    raster_check_coordinate(width);
    raster_check_coordinate(height);
}

static RasterPixel raster_encode(const Raster* instance, Color color) {
    RasterPixel pixel = {0};
    raster_formats[instance->format].encode(color, &pixel);
    return pixel;
}

static uint8_t* raster_get_pixel_address(Raster* instance, size_t x, size_t y) {
    const size_t pixel_size = raster_formats[instance->format].pixel_size;
    return instance->data + (y * instance->width + x) * pixel_size;
}

static void raster_plot(Raster* instance, int64_t x, int64_t y, const RasterPixel* pixel) {
    const bool is_inside = (x >= 0) && (y >= 0) && (x < (int64_t)instance->width) &&
                           (y < (int64_t)instance->height);
    if(is_inside) {
        raster_formats[instance->format].fill_span(
            raster_get_pixel_address(instance, x, y), 1, pixel);
    }
}

static RasterBox raster_box_from_rect(int32_t x, int32_t y, int32_t width, int32_t height) {
    const int32_t x_end = x + width;
    const int32_t y_end = y + height;

    const RasterBox box = {
        .left = MIN(x, x_end),
        .top = MIN(y, y_end),
        .right = MAX(x, x_end),
        .bottom = MAX(y, y_end),
    };

    return box;
}

static bool raster_box_is_empty(const RasterBox* box) {
    return (box->left >= box->right) || (box->top >= box->bottom);
}

static void raster_fill_box(Raster* instance, const RasterBox* box, const RasterPixel* pixel) {
    const RasterBox clipped = {
        .left = MAX(box->left, 0),
        .top = MAX(box->top, 0),
        .right = MIN(box->right, (int32_t)instance->width),
        .bottom = MIN(box->bottom, (int32_t)instance->height),
    };

    if(!raster_box_is_empty(&clipped)) {
        const RasterFillSpanHandler fill_span = raster_formats[instance->format].fill_span;
        const size_t span_length = clipped.right - clipped.left;

        for(int32_t y = clipped.top; y < clipped.bottom; ++y) {
            fill_span(raster_get_pixel_address(instance, clipped.left, y), span_length, pixel);
        }
    }
}

static RasterLineAxis raster_line_axis_from_points(int32_t from, int32_t to) {
    const int64_t delta = (int64_t)to - from;

    const RasterLineAxis axis = {
        .start = from,
        .step = (delta >= 0) ? 1 : -1,
        .length = (delta >= 0) ? delta : -delta,
    };

    return axis;
}

static RasterLine
    raster_line_from_points(const Raster* instance, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    const RasterLineAxis x_axis = raster_line_axis_from_points(x0, x1);
    const RasterLineAxis y_axis = raster_line_axis_from_points(y0, y1);
    const bool is_steep = y_axis.length > x_axis.length;

    const RasterLine line = {
        .major = is_steep ? y_axis : x_axis,
        .minor = is_steep ? x_axis : y_axis,
        .major_size = is_steep ? instance->height : instance->width,
        .is_steep = is_steep,
    };

    return line;
}

static void
    raster_line_get_visible_steps(const RasterLine* line, int64_t* out_first, int64_t* out_last) {
    const int64_t major_last = line->major_size - 1;
    const int64_t start = line->major.start;

    const int64_t first = (line->major.step > 0) ? -start : start - major_last;
    const int64_t last = (line->major.step > 0) ? major_last - start : start;

    *out_first = MAX(first, 0);
    *out_last = MIN(last, line->major.length);
}

/*
 * The minor offset at step i is floor((2 * i * minor + major) / (2 * major)): the exact
 * offset rounded to the nearest pixel. It is computed once for the first visible step
 * and then advanced incrementally, so that clipped lines keep the same pixels.
 */
static void
    raster_draw_line_steps(Raster* instance, const RasterLine* line, const RasterPixel* pixel) {
    int64_t first_step = 0;
    int64_t last_step = 0;
    raster_line_get_visible_steps(line, &first_step, &last_step);

    const int64_t denominator = 2 * line->major.length;
    const int64_t increment = 2 * line->minor.length;
    const int64_t numerator = first_step * increment + line->major.length;

    int64_t minor_offset = (denominator > 0) ? numerator / denominator : 0;
    int64_t remainder = (denominator > 0) ? numerator % denominator : 0;

    for(int64_t step = first_step; step <= last_step; ++step) {
        const int64_t major = line->major.start + step * line->major.step;
        const int64_t minor = line->minor.start + minor_offset * line->minor.step;

        if(line->is_steep) {
            raster_plot(instance, minor, major, pixel);
        } else {
            raster_plot(instance, major, minor, pixel);
        }

        remainder += increment;
        if((denominator > 0) && (remainder >= denominator)) {
            remainder -= denominator;
            minor_offset += 1;
        }
    }
}

size_t raster_get_alloc_size(RasterFormat format, size_t width, size_t height) {
    furi_check(format < RasterFormatMax);
    furi_check((width > 0) && (width <= RASTER_SIZE_MAX));
    furi_check((height > 0) && (height <= RASTER_SIZE_MAX));

    return sizeof(Raster) + width * height * raster_formats[format].pixel_size;
}

Raster* raster_alloc(RasterFormat format, size_t width, size_t height) {
    const size_t alloc_size = raster_get_alloc_size(format, width, height);

    Raster* instance = malloc(alloc_size);
    instance->format = format;
    instance->width = width;
    instance->height = height;
    instance->data_size = alloc_size - sizeof(Raster);

    return instance;
}

void raster_free(Raster* instance) {
    furi_check(instance);
    free(instance);
}

RasterFormat raster_get_format(const Raster* instance) {
    furi_check(instance);
    return instance->format;
}

size_t raster_get_width(const Raster* instance) {
    furi_check(instance);
    return instance->width;
}

size_t raster_get_height(const Raster* instance) {
    furi_check(instance);
    return instance->height;
}

const uint8_t* raster_get_data(const Raster* instance) {
    furi_check(instance);
    return instance->data;
}

size_t raster_get_data_size(const Raster* instance) {
    furi_check(instance);
    return instance->data_size;
}

void raster_copy(Raster* instance, const Raster* source) {
    furi_check(instance);
    furi_check(source);
    furi_check(instance->format == source->format);
    furi_check((instance->width == source->width) && (instance->height == source->height));

    memcpy(instance->data, source->data, instance->data_size);
}

void raster_fill(Raster* instance, Color color) {
    furi_check(instance);

    const RasterPixel pixel = raster_encode(instance, color);
    raster_formats[instance->format].fill_span(
        instance->data, instance->width * instance->height, &pixel);
}

void raster_set_pixel(Raster* instance, int32_t x, int32_t y, Color color) {
    furi_check(instance);
    raster_check_coordinate(x);
    raster_check_coordinate(y);

    const RasterPixel pixel = raster_encode(instance, color);
    raster_plot(instance, x, y, &pixel);
}

void raster_fill_rect(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    Color color) {
    furi_check(instance);
    raster_check_rect(x, y, width, height);

    const RasterPixel pixel = raster_encode(instance, color);
    const RasterBox box = raster_box_from_rect(x, y, width, height);
    raster_fill_box(instance, &box, &pixel);
}

void raster_stroke_rect(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    Color color) {
    furi_check(instance);
    raster_check_rect(x, y, width, height);

    const RasterPixel pixel = raster_encode(instance, color);
    const RasterBox box = raster_box_from_rect(x, y, width, height);

    if(!raster_box_is_empty(&box)) {
        const RasterBox edges[] = {
            {box.left, box.top, box.right, box.top + 1},
            {box.left, box.bottom - 1, box.right, box.bottom},
            {box.left, box.top + 1, box.left + 1, box.bottom - 1},
            {box.right - 1, box.top + 1, box.right, box.bottom - 1},
        };

        for(size_t i = 0; i < COUNT_OF(edges); ++i) {
            raster_fill_box(instance, &edges[i], &pixel);
        }
    }
}

void raster_draw_line(
    Raster* instance,
    int32_t x0,
    int32_t y0,
    int32_t x1,
    int32_t y1,
    Color color) {
    furi_check(instance);
    raster_check_coordinate(x0);
    raster_check_coordinate(y0);
    raster_check_coordinate(x1);
    raster_check_coordinate(y1);

    const RasterPixel pixel = raster_encode(instance, color);
    const RasterLine line = raster_line_from_points(instance, x0, y0, x1, y1);
    raster_draw_line_steps(instance, &line, &pixel);
}

static void raster_write_block(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    const uint32_t* colors,
    size_t stride,
    RasterPutSpanHandler write_span) {
    furi_assert(instance);
    raster_check_coordinate(x);
    raster_check_coordinate(y);
    furi_check((width >= 0) && (width <= RASTER_COORDINATE_MAX));
    furi_check((height >= 0) && (height <= RASTER_COORDINATE_MAX));
    furi_check(stride >= (size_t)width);

    const RasterBox clipped = {
        .left = MAX(x, 0),
        .top = MAX(y, 0),
        .right = MIN(x + width, (int32_t)instance->width),
        .bottom = MIN(y + height, (int32_t)instance->height),
    };

    if(!raster_box_is_empty(&clipped)) {
        furi_check(colors);

        const size_t span_length = clipped.right - clipped.left;

        for(int32_t row = clipped.top; row < clipped.bottom; ++row) {
            const uint32_t* row_colors =
                colors + (size_t)(row - y) * stride + (size_t)(clipped.left - x);
            write_span(
                raster_get_pixel_address(instance, clipped.left, row), span_length, row_colors);
        }
    }
}

void raster_put_pixels(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    const uint32_t* colors,
    size_t stride) {
    furi_check(instance);
    raster_write_block(
        instance, x, y, width, height, colors, stride, raster_formats[instance->format].put_span);
}

void raster_blend_pixels(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    const uint32_t* colors,
    size_t stride) {
    furi_check(instance);
    raster_write_block(
        instance, x, y, width, height, colors, stride, raster_formats[instance->format].blend_span);
}

bool raster_is_covered_by_rect(
    const Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height) {
    furi_check(instance);
    raster_check_rect(x, y, width, height);

    const RasterBox box = raster_box_from_rect(x, y, width, height);

    return (box.left <= 0) && (box.top <= 0) && (box.right >= (int32_t)instance->width) &&
           (box.bottom >= (int32_t)instance->height);
}
