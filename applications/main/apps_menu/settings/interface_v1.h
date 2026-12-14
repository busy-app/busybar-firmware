#pragma once

#include <setting_provider.h>

#include <js_app/js_app_common.h>

#define APPS_MENU_ACTIVE_APPLICATION_MAX_LEN  (JS_APP_ID_LEN_MAX)
#define APPS_MENU_ACTIVE_APPLICATION_MAX_SIZE (APPS_MENU_ACTIVE_APPLICATION_MAX_LEN + 1)

typedef struct {
    char active_application[APPS_MENU_ACTIVE_APPLICATION_MAX_SIZE];
} AppsMenuSettingsV1;

extern const SettingProviderSetting apps_menu_v1_settings_root;
