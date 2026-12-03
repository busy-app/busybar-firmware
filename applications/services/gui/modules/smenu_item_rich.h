/**
 * @file smenu_item_rich.h
 * @brief Rich text menu item widget.
 */
#pragma once

#include "private/smenu_item.h"

#ifdef __cplusplus
extern "C" {
#endif

/** SMenuItemRich opaque structure. */
typedef struct SMenuItemRich SMenuItemRich;

/**
 * @brief Create a new SMenuItemRich instance.
 *
 * @param[in,out] parent pointer to the parent Widget instance
 *
 * @returns pointer to the newly created SMenuItemRich instance
 */
SMenuItemRich* smenu_item_rich_alloc(Widget* parent);

/**
 * @brief Set the item primary label text.
 *
 * @param[in,out] instance pointer to the SMenuItemRich instance to be modified
 * @param[in] text zero-terminated string containing the item primary label
 */
void smenu_item_rich_set_primary_text(SMenuItemRich* instance, const char* text);

/**
 * @brief Set the item auxiliary label text.
 *
 * @param[in,out] instance pointer to the SMenuItemRich instance to be modified
 * @param[in] auxiliary_text zero-terminated string containing the auxiliary label (may be @c NULL)
 */
void smenu_item_rich_set_auxiliary_text(SMenuItemRich* instance, const char* auxiliary_text);

/**
 * @brief Show or hide the item arrow.
 *
 * @param[in,out] instance pointer to the SMenuItemRich instance to be modified
 * @param[in] is_arrow_enabled whether the arrow is visible
 */
void smenu_item_rich_set_arrow_enabled(SMenuItemRich* instance, bool is_arrow_enabled);

/**
 * @brief Set the item primary icon.
 *
 * The icon is hidden when @p source is @c NULL or cannot be loaded.
 *
 * @param[in,out] instance pointer to the SMenuItemRich instance to be modified
 * @param[in] source zero-terminated string containing the icon file path (may be @c NULL)
 */
void smenu_item_rich_set_primary_icon(SMenuItemRich* instance, const char* source);

/**
 * @brief Set the item auxiliary icon.
 *
 * The icon is hidden when @p source is @c NULL or cannot be loaded.
 *
 * @param[in,out] instance pointer to the SMenuItemRich instance to be modified
 * @param[in] source zero-terminated string containing the icon file path (may be @c NULL)
 */
void smenu_item_rich_set_auxiliary_icon(SMenuItemRich* instance, const char* source);

/**
 * @brief Get a pointer to the base class instance.
 *
 * The return value can be used in all SMenuItem methods.
 *
 * @param[in,out] instance pointer to the SMenuItemRich instance to be queried
 * @returns pointer to the base class instance
 */
SMenuItem* smenu_item_rich_get_base(SMenuItemRich* instance);

#ifdef __cplusplus
}
#endif
