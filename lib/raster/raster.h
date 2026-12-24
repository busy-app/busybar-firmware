/**
 * @file raster.h
 * @brief Pixel buffer with basic drawing primitives.
 *
 * A Raster owns a block of pixels in one of the supported formats and draws primitives into
 * it: pixels, filled and stroked rectangles with square or rounded corners, and lines. Every primitive is clipped to the
 * raster bounds, so any coordinates within the documented range are valid, including those
 * that lie entirely outside of the raster. raster_set_clip() limits the drawing further, to a
 * rectangle of the raster, and raster_set_opacity() mixes what is drawn with the pixels
 * underneath.
 *
 * Coordinates address pixels: (0, 0) is the top left pixel, x grows to the right and
 * y grows downwards. Rectangles cover the pixels from (x, y) inclusive to
 * (x + width, y + height) exclusive. A negative width or height extends the
 * rectangle to the left or upwards, respectively.
 *
 * Colours are given as Color values, or as 0xRRGGBB numbers for blocks of pixels. The alpha
 * component, or the highest byte of a number, is ignored: at the default opacity every primitive
 * overwrites the pixels it covers. The exceptions are raster_blend_pixels(), which takes
 * 0xAARRGGBB numbers and mixes them with the pixels underneath, and raster_fill_mask(), which
 * mixes a colour in by a separate opacity per pixel. Greyscale formats convert colours with
 * color_rgb_to_l8().
 *
 * The pixel data is stored row by row without padding. A Raster is not thread-safe.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <toolbox/color.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Largest absolute value of a coordinate, width or height passed to the drawing functions. */
#define RASTER_COORDINATE_MAX (1L << 29)

/** Largest raster width or height in pixels. */
#define RASTER_SIZE_MAX (4096U)

/** Raster opaque structure. */
typedef struct Raster Raster;

/** Pixel format of the raster data. */
typedef enum {
    RasterFormatL8, /**< 1 byte per pixel: luma. */
    RasterFormatBGR888, /**< 3 bytes per pixel: B, G, R. */
    RasterFormatMax, /**< Special value, equal to the number of formats. */
} RasterFormat;

/**
 * @brief Calculate how many bytes raster_alloc() will allocate.
 *
 * Use it to check that enough memory is available before allocating a raster.
 *
 * @param[in] format pixel format of the raster
 * @param[in] width raster width in pixels, from 1 to RASTER_SIZE_MAX
 * @param[in] height raster height in pixels, from 1 to RASTER_SIZE_MAX
 * @returns total allocation size in bytes, including the pixel data
 */
size_t raster_get_alloc_size(RasterFormat format, size_t width, size_t height);

/**
 * @brief Create a new Raster instance.
 *
 * All pixels are initially black.
 *
 * @param[in] format pixel format of the raster
 * @param[in] width raster width in pixels, from 1 to RASTER_SIZE_MAX
 * @param[in] height raster height in pixels, from 1 to RASTER_SIZE_MAX
 * @returns pointer to the newly created Raster instance, to be freed with raster_free()
 */
Raster* raster_alloc(RasterFormat format, size_t width, size_t height);

/**
 * @brief Delete a Raster instance.
 *
 * @param[in,out] instance pointer to the Raster instance to be deleted
 */
void raster_free(Raster* instance);

/**
 * @brief Get the pixel format of a Raster instance.
 *
 * @param[in] instance pointer to the Raster instance to be queried
 * @returns pixel format
 */
RasterFormat raster_get_format(const Raster* instance);

/**
 * @brief Get the width of a Raster instance.
 *
 * @param[in] instance pointer to the Raster instance to be queried
 * @returns width in pixels
 */
size_t raster_get_width(const Raster* instance);

/**
 * @brief Get the height of a Raster instance.
 *
 * @param[in] instance pointer to the Raster instance to be queried
 * @returns height in pixels
 */
size_t raster_get_height(const Raster* instance);

/**
 * @brief Get the pixel data of a Raster instance.
 *
 * The data is aligned for any type, as memory returned by malloc() is.
 *
 * @param[in] instance pointer to the Raster instance to be queried
 * @returns pointer to the pixel data, valid until the instance is freed
 */
const uint8_t* raster_get_data(const Raster* instance);

/**
 * @brief Get the pixel data size of a Raster instance.
 *
 * @param[in] instance pointer to the Raster instance to be queried
 * @returns pixel data size in bytes
 */
size_t raster_get_data_size(const Raster* instance);

/**
 * @brief Copy all pixels from another Raster instance, regardless of the clip.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] source pointer to the Raster instance to copy from, must have the same format and size
 */
void raster_copy(Raster* instance, const Raster* source);

/**
 * @brief Limit drawing to a rectangle.
 *
 * Every drawing function, raster_fill() included, then changes only the pixels inside both
 * the rectangle and the raster. The clip applies until it is set again or reset: a new
 * raster draws everywhere. raster_copy() and raster_is_covered_by_rect() ignore it.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x column of the rectangle origin
 * @param[in] y row of the rectangle origin
 * @param[in] width rectangle width in pixels, negative to extend to the left
 * @param[in] height rectangle height in pixels, negative to extend upwards
 */
void raster_set_clip(Raster* instance, int32_t x, int32_t y, int32_t width, int32_t height);

/**
 * @brief Let drawing change every pixel of the raster again.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 */
void raster_reset_clip(Raster* instance);

/**
 * @brief Set the opacity of everything drawn.
 *
 * Every drawing function, raster_fill() included, then mixes what it draws with the pixels
 * underneath: 0 keeps them, 255 replaces them, and the values in between mix the two in
 * proportion, as in raster_blend_pixels(). raster_blend_pixels() and raster_fill_mask() multiply
 * their own opacity by it. The opacity applies until it is set again: a new raster draws opaque.
 * raster_copy() ignores it.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] opacity from 0 (transparent) to 255 (opaque)
 */
void raster_set_opacity(Raster* instance, uint8_t opacity);

/**
 * @brief Fill the raster with a colour, within its clip.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] color fill colour
 */
void raster_fill(Raster* instance, Color color);

/**
 * @brief Set the colour of a single pixel.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x pixel column
 * @param[in] y pixel row
 * @param[in] color pixel colour
 */
void raster_set_pixel(Raster* instance, int32_t x, int32_t y, Color color);

/**
 * @brief Fill a rectangle with a colour.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x column of the rectangle origin
 * @param[in] y row of the rectangle origin
 * @param[in] width rectangle width in pixels, negative to extend to the left
 * @param[in] height rectangle height in pixels, negative to extend upwards
 * @param[in] color fill colour
 */
void raster_fill_rect(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    Color color);

/**
 * @brief Draw a 1 pixel wide outline of a rectangle.
 *
 * The outline consists of the outermost pixels of the area that raster_fill_rect()
 * would fill with the same arguments.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x column of the rectangle origin
 * @param[in] y row of the rectangle origin
 * @param[in] width rectangle width in pixels, negative to extend to the left
 * @param[in] height rectangle height in pixels, negative to extend upwards
 * @param[in] color outline colour
 */
void raster_stroke_rect(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    Color color);

/**
 * @brief Fill a rectangle with rounded corners.
 *
 * Each corner is a quarter of a filled circle that is 2 * radius + 1 pixels across and has a pixel
 * at its center: the circle of the midpoint circle algorithm, whose outline is the pixel nearest to
 * the exact circle in every row and column. A square of that size is filled with that circle.
 *
 * A radius too large for the rectangle is reduced to the largest that fits: (side - 1) / 2 of the
 * shorter side, rounded down. A side with an even number of pixels then has a straight part of
 * 2 pixels between its corners. Radius 0 fills the same pixels as raster_fill_rect().
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x column of the rectangle origin
 * @param[in] y row of the rectangle origin
 * @param[in] width rectangle width in pixels, negative to extend to the left
 * @param[in] height rectangle height in pixels, negative to extend upwards
 * @param[in] radius corner radius in pixels, from 0 to RASTER_COORDINATE_MAX
 * @param[in] color fill colour
 */
void raster_fill_round_rect(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    int32_t radius,
    Color color);

/**
 * @brief Draw a 1 pixel wide outline of a rectangle with rounded corners.
 *
 * The outline consists of the pixels of the area that raster_fill_round_rect() would fill with the
 * same arguments that have a pixel outside of the area above, below, to the left or to the right.
 * It covers each pixel once. Radius 0 draws the same pixels as raster_stroke_rect().
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x column of the rectangle origin
 * @param[in] y row of the rectangle origin
 * @param[in] width rectangle width in pixels, negative to extend to the left
 * @param[in] height rectangle height in pixels, negative to extend upwards
 * @param[in] radius corner radius in pixels, from 0 to RASTER_COORDINATE_MAX
 * @param[in] color outline colour
 */
void raster_stroke_round_rect(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    int32_t radius,
    Color color);

/**
 * @brief Draw a 1 pixel wide line, including both end points.
 *
 * The line has one pixel per column (or per row, if it is steeper than 45 degrees):
 * the pixel nearest to the exact line, with halfway cases rounded away from the start point.
 * Clipping does not change which pixels are drawn inside the raster.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x0 column of the start point
 * @param[in] y0 row of the start point
 * @param[in] x1 column of the end point
 * @param[in] y1 row of the end point
 * @param[in] color line colour
 */
void raster_draw_line(Raster* instance, int32_t x0, int32_t y0, int32_t x1, int32_t y1, Color color);

/**
 * @brief Draw a block of pixels from an array of colours.
 *
 * The block is @p width pixels wide and @p height pixels high, and its top left pixel lands
 * on (x, y). The colours are read row by row: row r of the block starts at
 * @p colors[r * stride]. The parts of the block outside of the raster are skipped.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x column of the top left pixel of the block
 * @param[in] y row of the top left pixel of the block
 * @param[in] width block width in pixels, from 0 to RASTER_COORDINATE_MAX
 * @param[in] height block height in pixels, from 0 to RASTER_COORDINATE_MAX
 * @param[in] colors pointer to the colours in the 0xRRGGBB format, at least
 *            (height - 1) * stride + width of them (can be @c NULL if the block is empty)
 * @param[in] stride number of colours from the start of one row to the start of the next,
 *            at least @p width
 */
void raster_put_pixels(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    const uint32_t* colors,
    size_t stride);

/**
 * @brief Draw a block of pixels with transparency from an array of colours.
 *
 * Works like raster_put_pixels(), but the highest byte of each colour is its opacity: 0x00 keeps
 * the pixel underneath, 0xFF replaces it, and the values in between mix the two in proportion,
 * rounded to the nearest value. The colours are not premultiplied by their opacity.
 * Greyscale formats mix the brightness of the colour with the pixel underneath.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x column of the top left pixel of the block
 * @param[in] y row of the top left pixel of the block
 * @param[in] width block width in pixels, from 0 to RASTER_COORDINATE_MAX
 * @param[in] height block height in pixels, from 0 to RASTER_COORDINATE_MAX
 * @param[in] colors pointer to the colours in the 0xAARRGGBB format, at least
 *            (height - 1) * stride + width of them (can be @c NULL if the block is empty)
 * @param[in] stride number of colours from the start of one row to the start of the next,
 *            at least @p width
 */
void raster_blend_pixels(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    const uint32_t* colors,
    size_t stride);

/**
 * @brief Draw a colour through a coverage mask.
 *
 * Each mask value is the opacity of the colour over one pixel of a @p width by @p height
 * block whose top left pixel lands on (x, y): 0 keeps the pixel, 255 replaces it with the
 * colour, and the values in between mix the two, as in raster_blend_pixels(). Row r of the
 * block starts at @p coverage[r * stride]. The parts of the block outside of the raster are
 * skipped.
 *
 * @param[in,out] instance pointer to the Raster instance to be modified
 * @param[in] x column of the top left pixel of the block
 * @param[in] y row of the top left pixel of the block
 * @param[in] width block width in pixels, from 0 to RASTER_COORDINATE_MAX
 * @param[in] height block height in pixels, from 0 to RASTER_COORDINATE_MAX
 * @param[in] coverage pointer to the mask values, at least (height - 1) * stride + width of them
 *            (can be @c NULL if the block is empty)
 * @param[in] stride number of mask values from the start of one row to the start of the next,
 *            at least @p width
 * @param[in] color colour to draw, its alpha component is ignored
 */
void raster_fill_mask(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    const uint8_t* coverage,
    size_t stride,
    Color color);

/**
 * @brief Check whether a rectangle covers every pixel of the raster.
 *
 * @param[in] instance pointer to the Raster instance to be queried
 * @param[in] x column of the rectangle origin
 * @param[in] y row of the rectangle origin
 * @param[in] width rectangle width in pixels, negative to extend to the left
 * @param[in] height rectangle height in pixels, negative to extend upwards
 * @returns @c true if the rectangle covers the whole raster: raster_fill_rect() with the same
 *          arguments then overwrites every pixel, unless a clip or an opacity below 255 is set
 */
bool raster_is_covered_by_rect(
    const Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height);

#ifdef __cplusplus
}
#endif
