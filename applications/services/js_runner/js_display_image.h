/**
 * @file js_display_image.h
 * @brief Image decoded from a file, for drawing on a drawing surface.
 *
 * An image is loaded once and keeps its decoded pixels in the 0xAARRGGBB format, with the
 * opacity not premultiplied, until it is freed. Any format that the LVGL image decoders support
 * can be loaded: PNG files and LVGL binary images (the `.image` files of the firmware).
 *
 * The file is read without the GUI lock, and only decoding takes it. Before decoding, the image
 * size is checked against the memory budget given by the caller and the memory that decoding
 * needs at its peak is checked against the free heap, because running out of heap is fatal.
 *
 * Loading and freeing take the GUI lock, so they must not be called with the lock held.
 */
#pragma once

#include <gui/gui.h>

typedef struct JsDisplayImage JsDisplayImage;

/** Result of loading an image. */
typedef enum {
    JsDisplayImageLoadErrorNone, /**< The image is loaded. */
    JsDisplayImageLoadErrorNotFound, /**< The file does not exist or cannot be read. */
    JsDisplayImageLoadErrorFormat, /**< The file is not an image in a supported format. */
    JsDisplayImageLoadErrorBudget, /**< The decoded image is larger than the budget left. */
    JsDisplayImageLoadErrorMemory, /**< There is not enough free heap to load the image. */
    JsDisplayImageLoadErrorMax, /**< Special value, equal to the number of results. */
} JsDisplayImageLoadError;

/**
 * @brief Load and decode an image file.
 *
 * @param[in,out] gui pointer to the Gui instance, kept by the image until it is freed
 * @param[in] path pointer to the zero-terminated absolute path of the file
 * @param[in] budget_size largest decoded size in bytes (see js_display_image_get_size()) allowed
 * @param[out] out_image pointer to the loaded image, to be freed with js_display_image_free();
 *             set to @c NULL unless the result is JsDisplayImageLoadErrorNone
 * @returns JsDisplayImageLoadErrorNone on success, the reason of the failure otherwise
 */
JsDisplayImageLoadError js_display_image_load(
    Gui* gui,
    const char* path,
    size_t budget_size,
    JsDisplayImage** out_image);

/**
 * @brief Free an image.
 *
 * @param[in,out] instance pointer to the image to be freed
 */
void js_display_image_free(JsDisplayImage* instance);

/**
 * @brief Get the image width.
 *
 * @param[in] instance pointer to the image to be queried
 * @returns width in pixels
 */
size_t js_display_image_get_width(const JsDisplayImage* instance);

/**
 * @brief Get the image height.
 *
 * @param[in] instance pointer to the image to be queried
 * @returns height in pixels
 */
size_t js_display_image_get_height(const JsDisplayImage* instance);

/**
 * @brief Get the size of the decoded image, as counted against the memory budget.
 *
 * @param[in] instance pointer to the image to be queried
 * @returns 4 bytes per pixel times the number of pixels
 */
size_t js_display_image_get_size(const JsDisplayImage* instance);

/**
 * @brief Get the decoded pixels.
 *
 * @param[in] instance pointer to the image to be queried
 * @param[out] out_stride number of pixels from the start of one row to the start of the next
 * @returns pointer to the pixels in the 0xAARRGGBB format, row by row, valid until the image is freed
 */
const uint32_t* js_display_image_get_pixels(const JsDisplayImage* instance, size_t* out_stride);
