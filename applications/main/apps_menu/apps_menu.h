/**
 * @file apps_menu.h
 * @brief Applications Menu public APIs.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Request AppsMenu to forget the most recent application.
 *
 * Next time the AppsMenu is run, it will show the applications menu
 * instead of going directly into the most recent application.
 */
void apps_menu_forget_current_app(void);

/**
 * @brief Request AppsMenu to remember an application as the most recent one.
 *
 * Next time the AppsMenu is run, it will go directly into this application
 * instead of showing the applications menu.
 *
 * @param[in] app_id zero-terminated string containing the ID of the application
 */
void apps_menu_set_current_app(const char* app_id);

#ifdef __cplusplus
}
#endif
