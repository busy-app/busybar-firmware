/**
 * @file js_display_surface.h
 * @brief Double-buffered drawing surface covering the Main layer of one display.
 *
 * The surface shows one raster (the front) and lets the owner draw into the other
 * (the back) without the GUI lock. js_display_surface_present() shows the back raster
 * and swaps the two. The content is kept between frames: the next frame starts from
 * the presented one, copied lazily on the first draw that does not overwrite every pixel.
 *
 * All functions must be called from the same thread.
 */
#pragma once

#include <gui/gui.h>
#include <toolbox/raster.h>

typedef struct JsDisplaySurface JsDisplaySurface;

/**
 * @brief Create a surface on the Main layer of a display.
 *
 * @param[in,out] gui pointer to the Gui instance
 * @param[in] display_id display to create the surface on
 * @returns pointer to the new surface, or @c NULL if there is not enough heap for its buffers
 */
JsDisplaySurface* js_display_surface_alloc(Gui* gui, GuiDisplayId display_id);

/**
 * @brief Remove a surface from the display and delete it.
 *
 * @param[in,out] instance pointer to the surface to be deleted
 */
void js_display_surface_free(JsDisplaySurface* instance);

/**
 * @brief Get the surface width.
 *
 * @param[in] instance pointer to the surface to be queried
 * @returns width in pixels
 */
size_t js_display_surface_get_width(const JsDisplaySurface* instance);

/**
 * @brief Get the surface height.
 *
 * @param[in] instance pointer to the surface to be queried
 * @returns height in pixels
 */
size_t js_display_surface_get_height(const JsDisplaySurface* instance);

/**
 * @brief Check whether a rectangle covers the whole surface.
 *
 * @param[in] instance pointer to the surface to be queried
 * @param[in] x column of the rectangle origin
 * @param[in] y row of the rectangle origin
 * @param[in] width rectangle width in pixels
 * @param[in] height rectangle height in pixels
 * @returns @c true if filling the rectangle overwrites every pixel (see raster_is_covered_by_rect())
 */
bool js_display_surface_is_covered_by_rect(
    const JsDisplaySurface* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height);

/**
 * @brief Get the raster to draw the next frame into.
 *
 * @param[in,out] instance pointer to the surface
 * @param[in] will_overwrite @c true if the caller is about to overwrite every pixel, which
 *            skips copying the presented frame into the raster
 * @returns pointer to the back raster, valid until the next present or until the surface is freed
 */
Raster* js_display_surface_get_back_raster(JsDisplaySurface* instance, bool will_overwrite);

/**
 * @brief Show the frame drawn since the last present.
 *
 * Does nothing unless js_display_surface_get_back_raster() was called since the surface
 * was created or last presented.
 *
 * @param[in,out] instance pointer to the surface
 */
void js_display_surface_present(JsDisplaySurface* instance);
