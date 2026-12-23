/**
 * @file font_registry.h
 * @brief Loads fonts from storage
 */
#pragma once

#include <lvgl.h>
#include "fonts.h"

#define RECORD_FONT_REGISTRY "font_registry"

typedef struct FontRegistry FontRegistry;

/** Fonts that applications choose by name, e.g. in the display/draw HTTP request. */
typedef enum {
    FontRegistryNamedFontTiny, /**< "tiny" */
    FontRegistryNamedFontSmall, /**< "small" */
    FontRegistryNamedFontNormal, /**< "normal" */
    FontRegistryNamedFontCondensed, /**< "condensed" */
    FontRegistryNamedFontBold, /**< "bold" */
    FontRegistryNamedFontLarge, /**< "large" */
    FontRegistryNamedFontExtraLarge, /**< "extra_large" */
    FontRegistryNamedFontGlobal, /**< "global" */
    FontRegistryNamedFontSuperscript, /**< "superscript" */
    FontRegistryNamedFontMax, /**< Special value, equal to the number of named fonts. */
} FontRegistryNamedFont;

/**
 * @brief Find a font by the name that applications use for it.
 *
 * @param[in] name pointer to a zero-terminated font name, e.g. "small"
 * @returns the font with this name, or FontRegistryNamedFontMax if there is none
 */
FontRegistryNamedFont font_registry_find_named_font(const char* name);

/**
 * @brief Get the path of a named font, to be passed to font_registry_load_font().
 *
 * @param[in] font named font, less than FontRegistryNamedFontMax
 * @returns pointer to a zero-terminated path in static memory
 */
const char* font_registry_get_named_font_path(FontRegistryNamedFont font);

/**
 * @param[inout] instance FontRegistry instance
 * @param[in] font_path Path to the font in Storage in LVGL format
 * 
 * @returns The requested font, or a fallback font if it couldn't be loaded
 * 
 * @warning Only use this function from widgets internally
 */
const lv_font_t* font_registry_load_font(FontRegistry* instance, const char* font_path);

/**
 * @brief Load a font, or report that it can't be loaded.
 *
 * Works like font_registry_load_font(), except that a font which fails to load is
 * not replaced with the default font.
 *
 * @param[in,out] instance FontRegistry instance
 * @param[in] font_path Path to the font in Storage in LVGL format
 *
 * @returns The requested font, to be released with font_registry_unload_font(), or
 *          @c NULL if it couldn't be loaded
 *
 * @note The font it returns may be shared with other users, so it must not be changed.
 */
const lv_font_t* font_registry_try_load_font(FontRegistry* instance, const char* font_path);

/**
 * @param[inout] instance FontRegistry instance
 * @param[in] font Previously loaded font
 * 
 * @warning Only use this function from widgets internally
 */
void font_registry_unload_font(FontRegistry* instance, const lv_font_t* font);
