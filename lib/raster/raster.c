#include "raster_i.h"

#include <limits.h>
#include <stdalign.h>
#include <stddef.h>
#include <string.h>

#include <core/check.h>

typedef struct {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} RasterBox;

#define RASTER_SQRT_BIT_FIRST (UINT64_C(1) << (sizeof(uint64_t) * CHAR_BIT - 2))

/** A rectangle with corners that are quarters of a circle around a pixel. */
typedef struct {
    RasterBox box;
    int32_t radius; /**< Fits the box: the circle is not wider or higher than it. */
    int32_t center_left; /**< Column of the centers of the left corners. */
    int32_t center_right; /**< Column of the centers of the right corners. */
    int32_t center_top; /**< Row of the centers of the top corners. */
    int32_t center_bottom; /**< Row of the centers of the bottom corners. */
} RasterRoundBox;

typedef struct {
    int32_t start;
    int32_t step;
    int64_t length;
} RasterLineAxis;

typedef struct {
    RasterLineAxis major;
    RasterLineAxis minor;
    int64_t major_first; /**< First column (or row, if steep) of the clip. */
    int64_t major_last; /**< Last column (or row, if steep) of the clip. */
    bool is_steep;
} RasterLine;

struct Raster {
    RasterFormat format;
    size_t width;
    size_t height;
    size_t data_size;
    RasterBox clip; /**< Within the raster bounds. */
    uint8_t opacity;
    // LVGL draws from the pixels in place and requires them aligned, whatever the fields above
    alignas(max_align_t) uint8_t data[];
};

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

// Every byte of the supported formats is a channel, so a pixel is mixed byte by byte
static void
    raster_mix_pixel(uint8_t* data, size_t pixel_size, const RasterPixel* pixel, uint8_t alpha) {
    for(size_t byte = 0; byte < pixel_size; ++byte) {
        data[byte] = raster_blend_channel(pixel->bytes[byte], data[byte], alpha);
    }
}

// Writes a run of pixels of one colour, mixed by the raster's opacity
static void raster_paint_span(
    Raster* instance,
    uint8_t* data,
    size_t pixels_count,
    const RasterPixel* pixel) {
    const size_t pixel_size = raster_formats[instance->format].pixel_size;

    if(instance->opacity == UINT8_MAX) {
        raster_formats[instance->format].fill_span(data, pixels_count, pixel);
    } else if(instance->opacity != 0) {
        for(size_t i = 0; i < pixels_count; ++i) {
            raster_mix_pixel(data + i * pixel_size, pixel_size, pixel, instance->opacity);
        }
    }
}

static void raster_plot(Raster* instance, int64_t x, int64_t y, const RasterPixel* pixel) {
    const RasterBox* clip = &instance->clip;
    const bool is_inside = (x >= clip->left) && (y >= clip->top) && (x < clip->right) &&
                           (y < clip->bottom);
    if(is_inside) {
        raster_paint_span(instance, raster_get_pixel_address(instance, x, y), 1, pixel);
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

static RasterBox raster_box_intersect(const RasterBox* box, const RasterBox* other) {
    const RasterBox intersection = {
        .left = MAX(box->left, other->left),
        .top = MAX(box->top, other->top),
        .right = MIN(box->right, other->right),
        .bottom = MIN(box->bottom, other->bottom),
    };

    return intersection;
}

static RasterBox raster_get_bounds(const Raster* instance) {
    const RasterBox bounds = {0, 0, (int32_t)instance->width, (int32_t)instance->height};
    return bounds;
}

static void raster_fill_box(Raster* instance, const RasterBox* box, const RasterPixel* pixel) {
    const RasterBox clipped = raster_box_intersect(box, &instance->clip);

    if(!raster_box_is_empty(&clipped)) {
        const size_t span_length = clipped.right - clipped.left;

        for(int32_t y = clipped.top; y < clipped.bottom; ++y) {
            raster_paint_span(
                instance, raster_get_pixel_address(instance, clipped.left, y), span_length, pixel);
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

    const RasterBox* clip = &instance->clip;

    const RasterLine line = {
        .major = is_steep ? y_axis : x_axis,
        .minor = is_steep ? x_axis : y_axis,
        .major_first = is_steep ? clip->top : clip->left,
        .major_last = (is_steep ? clip->bottom : clip->right) - 1,
        .is_steep = is_steep,
    };

    return line;
}

static void
    raster_line_get_visible_steps(const RasterLine* line, int64_t* out_first, int64_t* out_last) {
    const int64_t start = line->major.start;

    const int64_t first = (line->major.step > 0) ? line->major_first - start :
                                                   start - line->major_last;
    const int64_t last = (line->major.step > 0) ? line->major_last - start :
                                                  start - line->major_first;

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
    instance->clip = raster_get_bounds(instance);
    instance->opacity = UINT8_MAX;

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

void raster_set_clip(Raster* instance, int32_t x, int32_t y, int32_t width, int32_t height) {
    furi_check(instance);
    raster_check_rect(x, y, width, height);

    const RasterBox box = raster_box_from_rect(x, y, width, height);
    const RasterBox bounds = raster_get_bounds(instance);
    const RasterBox clip = raster_box_intersect(&box, &bounds);
    const RasterBox empty = {0};

    instance->clip = raster_box_is_empty(&clip) ? empty : clip;
}

void raster_reset_clip(Raster* instance) {
    furi_check(instance);
    instance->clip = raster_get_bounds(instance);
}

void raster_set_opacity(Raster* instance, uint8_t opacity) {
    furi_check(instance);
    instance->opacity = opacity;
}

void raster_fill(Raster* instance, Color color) {
    furi_check(instance);

    const RasterPixel pixel = raster_encode(instance, color);
    const RasterBox bounds = raster_get_bounds(instance);

    if(memcmp(&instance->clip, &bounds, sizeof(RasterBox)) == 0) {
        raster_paint_span(instance, instance->data, instance->width * instance->height, &pixel);
    } else {
        raster_fill_box(instance, &instance->clip, &pixel);
    }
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

    // A rectangle one pixel high or wide has a single edge there: drawing it twice would mix it twice
    if(!raster_box_is_empty(&box)) {
        const int32_t bottom_edge_top = MAX(box.bottom - 1, box.top + 1);
        const int32_t right_edge_left = MAX(box.right - 1, box.left + 1);

        const RasterBox edges[] = {
            {box.left, box.top, box.right, box.top + 1},
            {box.left, bottom_edge_top, box.right, box.bottom},
            {box.left, box.top + 1, box.left + 1, box.bottom - 1},
            {right_edge_left, box.top + 1, box.right, box.bottom - 1},
        };

        for(size_t i = 0; i < COUNT_OF(edges); ++i) {
            raster_fill_box(instance, &edges[i], &pixel);
        }
    }
}

// Rounded down
static uint64_t raster_sqrt(uint64_t value) {
    uint64_t root = 0;
    uint64_t bit = RASTER_SQRT_BIT_FIRST;

    while(bit > value) {
        bit >>= 2;
    }

    while(bit != 0) {
        if(value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }

    return root;
}

// How many columns past its center column the circle of the midpoint circle algorithm covers in a row
// that many rows away from its center row, or -1 past the circle. With a the larger and b the smaller
// of the distances from the center, the circle covers the pixel if a * (a - 1) + b * b < radius²:
// its outline is the pixel nearest to the exact circle in every row and column.
static int32_t raster_get_arc_extent(int32_t radius, int32_t row) {
    furi_assert(row >= 0);

    int32_t extent = -1;

    if(row == 0) {
        extent = radius;
    } else if(row <= radius) {
        const int64_t radius_squared = (int64_t)radius * radius;
        const int64_t steep_limit = radius_squared - (int64_t)row * row;
        int64_t column = (int64_t)raster_sqrt(MAX(steep_limit, 0)) + 1;

        while((column >= row) && (column * (column - 1) >= steep_limit)) {
            --column;
        }

        if(column >= row) {
            extent = (int32_t)column;
        } else {
            extent = (int32_t)raster_sqrt(radius_squared - (int64_t)row * (row - 1) - 1);
        }
    }

    return extent;
}

static RasterRoundBox
    raster_round_box_from_rect(int32_t x, int32_t y, int32_t width, int32_t height, int32_t radius) {
    const RasterBox box = raster_box_from_rect(x, y, width, height);
    const int32_t shorter_side = MIN(box.right - box.left, box.bottom - box.top);
    const int32_t fitting_radius = MIN(radius, MAX(shorter_side - 1, 0) / 2);

    const RasterRoundBox round_box = {
        .box = box,
        .radius = fitting_radius,
        .center_left = box.left + fitting_radius,
        .center_right = box.right - 1 - fitting_radius,
        .center_top = box.top + fitting_radius,
        .center_bottom = box.bottom - 1 - fitting_radius,
    };

    return round_box;
}

// 0 between the top and bottom corner centers
static int32_t raster_round_box_get_arc_row(const RasterRoundBox* round_box, int32_t y) {
    return MAX(MAX(round_box->center_top - y, y - round_box->center_bottom), 0);
}

static void raster_fill_row(
    Raster* instance,
    int32_t y,
    int32_t first_column,
    int32_t last_column,
    const RasterPixel* pixel) {
    const RasterBox row = {first_column, y, last_column + 1, y + 1};
    raster_fill_box(instance, &row, pixel);
}

static void raster_check_radius(int32_t radius) {
    furi_check((radius >= 0) && (radius <= RASTER_COORDINATE_MAX));
}

void raster_fill_round_rect(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    int32_t radius,
    Color color) {
    furi_check(instance);
    raster_check_rect(x, y, width, height);
    raster_check_radius(radius);

    const RasterPixel pixel = raster_encode(instance, color);
    const RasterRoundBox round_box = raster_round_box_from_rect(x, y, width, height, radius);
    const int32_t top = MAX(round_box.box.top, instance->clip.top);
    const int32_t bottom = MIN(round_box.box.bottom, instance->clip.bottom);

    if(!raster_box_is_empty(&round_box.box)) {
        for(int32_t row = top; row < bottom; ++row) {
            const int32_t extent = raster_get_arc_extent(
                round_box.radius, raster_round_box_get_arc_row(&round_box, row));
            raster_fill_row(
                instance,
                row,
                round_box.center_left - extent,
                round_box.center_right + extent,
                &pixel);
        }
    }
}

// A pixel is in the outline if a pixel next to it is outside of the shape. Every pixel nearer to the
// corner center than the extent of the next row outwards has the shape on all four sides.
static void raster_stroke_round_box_row(
    Raster* instance,
    const RasterRoundBox* round_box,
    int32_t row,
    const RasterPixel* pixel) {
    const int32_t arc_row = raster_round_box_get_arc_row(round_box, row);
    const int32_t extent = raster_get_arc_extent(round_box->radius, arc_row);
    const int32_t first_column = round_box->center_left - extent;
    const int32_t last_column = round_box->center_right + extent;
    const bool is_edge = (row == round_box->box.top) || (row == round_box->box.bottom - 1);

    const int32_t inner_extent =
        MIN(raster_get_arc_extent(round_box->radius, arc_row + 1) + 1, extent);
    const int32_t left_last_column = round_box->center_left - inner_extent;
    const int32_t right_first_column = round_box->center_right + inner_extent;

    if(is_edge || (left_last_column + 1 >= right_first_column)) {
        raster_fill_row(instance, row, first_column, last_column, pixel);
    } else {
        raster_fill_row(instance, row, first_column, left_last_column, pixel);
        raster_fill_row(instance, row, right_first_column, last_column, pixel);
    }
}

void raster_stroke_round_rect(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    int32_t radius,
    Color color) {
    furi_check(instance);
    raster_check_rect(x, y, width, height);
    raster_check_radius(radius);

    const RasterPixel pixel = raster_encode(instance, color);
    const RasterRoundBox round_box = raster_round_box_from_rect(x, y, width, height, radius);
    const int32_t top = MAX(round_box.box.top, instance->clip.top);
    const int32_t bottom = MIN(round_box.box.bottom, instance->clip.bottom);

    if(!raster_box_is_empty(&round_box.box)) {
        for(int32_t row = top; row < bottom; ++row) {
            raster_stroke_round_box_row(instance, &round_box, row, &pixel);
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

// Checks the arguments of a block of pixels read from an array, and clips it to the raster's clip
static RasterBox raster_clip_block(
    const Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    size_t stride) {
    raster_check_coordinate(x);
    raster_check_coordinate(y);
    furi_check((width >= 0) && (width <= RASTER_COORDINATE_MAX));
    furi_check((height >= 0) && (height <= RASTER_COORDINATE_MAX));
    furi_check(stride >= (size_t)width);

    const RasterBox block = {x, y, x + width, y + height};
    return raster_box_intersect(&block, &instance->clip);
}

// Opaque 0xRRGGBB colours are copied; otherwise they are mixed by their alpha and the opacity
static void raster_write_block(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    const uint32_t* colors,
    size_t stride,
    bool has_alpha) {
    furi_assert(instance);

    const RasterBox clipped = raster_clip_block(instance, x, y, width, height, stride);

    if(!raster_box_is_empty(&clipped) && (instance->opacity != 0)) {
        furi_check(colors);

        const RasterFormatDescriptor* format = &raster_formats[instance->format];
        const bool is_copy = !has_alpha && (instance->opacity == UINT8_MAX);
        const size_t span_length = clipped.right - clipped.left;

        for(int32_t row = clipped.top; row < clipped.bottom; ++row) {
            const uint32_t* row_colors =
                colors + (size_t)(row - y) * stride + (size_t)(clipped.left - x);
            uint8_t* data = raster_get_pixel_address(instance, clipped.left, row);

            if(is_copy) {
                format->put_span(data, span_length, row_colors);
            } else {
                format->blend_span(data, span_length, row_colors, has_alpha, instance->opacity);
            }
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
    raster_write_block(instance, x, y, width, height, colors, stride, false);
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
    raster_write_block(instance, x, y, width, height, colors, stride, true);
}

static void raster_fill_mask_span(
    uint8_t* data,
    size_t pixels_count,
    size_t pixel_size,
    const uint8_t* coverage,
    const RasterPixel* pixel,
    uint8_t opacity) {
    for(size_t i = 0; i < pixels_count; ++i) {
        const uint8_t alpha = raster_scale_alpha(coverage[i], opacity);

        if(alpha != 0) {
            raster_mix_pixel(data, pixel_size, pixel, alpha);
        }

        data += pixel_size;
    }
}

void raster_fill_mask(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    const uint8_t* coverage,
    size_t stride,
    Color color) {
    furi_check(instance);

    const RasterBox clipped = raster_clip_block(instance, x, y, width, height, stride);

    if(!raster_box_is_empty(&clipped)) {
        furi_check(coverage);

        const RasterPixel pixel = raster_encode(instance, color);
        const size_t pixel_size = raster_formats[instance->format].pixel_size;
        const size_t span_length = clipped.right - clipped.left;

        for(int32_t row = clipped.top; row < clipped.bottom; ++row) {
            const uint8_t* row_coverage =
                coverage + (size_t)(row - y) * stride + (size_t)(clipped.left - x);
            raster_fill_mask_span(
                raster_get_pixel_address(instance, clipped.left, row),
                span_length,
                pixel_size,
                row_coverage,
                &pixel,
                instance->opacity);
        }
    }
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
