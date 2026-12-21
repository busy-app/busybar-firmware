#include "settings.h"
#include "migrations.h"

#include <storage/storage.h>

#define APPS_MENU_SETTINGS_DIR_PATH  EXT_PATH("apps_data/apps_menu")
#define APPS_MENU_SETTINGS_FILE_PATH APPS_MENU_SETTINGS_DIR_PATH "/settings.json"
#define APPS_MENU_SETTINGS_VERSION   2
#define APPS_MENU_SETTINGS_ROOT      apps_menu_v2_settings_root

static void apps_menu_settings_ensure_path(void) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_mkpath(storage, APPS_MENU_SETTINGS_DIR_PATH);
    furi_record_close(RECORD_STORAGE);
}

bool apps_menu_settings_reset(AppsMenuSettings* settings) {
    apps_menu_settings_ensure_path();

    SettingProvider* provider = setting_provider_alloc(
        APPS_MENU_SETTINGS_FILE_PATH,
        APPS_MENU_SETTINGS_VERSION,
        apps_menu_settings_migrations,
        apps_menu_settings_migrations_count);

    const bool is_successful =
        setting_provider_reset(provider, &APPS_MENU_SETTINGS_ROOT, settings);
    setting_provider_free(provider);

    return is_successful;
}

bool apps_menu_settings_load(AppsMenuSettings* settings) {
    furi_check(settings);

    apps_menu_settings_ensure_path();

    SettingProvider* provider = setting_provider_alloc(
        APPS_MENU_SETTINGS_FILE_PATH,
        APPS_MENU_SETTINGS_VERSION,
        apps_menu_settings_migrations,
        apps_menu_settings_migrations_count);

    const bool is_successful = setting_provider_load(provider, &APPS_MENU_SETTINGS_ROOT, settings);
    setting_provider_free(provider);

    return is_successful;
}

bool apps_menu_settings_save(const AppsMenuSettings* settings) {
    furi_check(settings);

    apps_menu_settings_ensure_path();

    SettingProvider* provider = setting_provider_alloc(
        APPS_MENU_SETTINGS_FILE_PATH,
        APPS_MENU_SETTINGS_VERSION,
        apps_menu_settings_migrations,
        apps_menu_settings_migrations_count);

    const bool is_successful = setting_provider_save(provider, &APPS_MENU_SETTINGS_ROOT, settings);
    setting_provider_free(provider);

    return is_successful;
}
