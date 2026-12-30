#include "settings.h"
#include "migrations.h"

#include <storage/storage.h>

#define POWER_SETTINGS_FILE_PATH APP_DATA_PATH("settings.json")
#define POWER_SETTINGS_VERSION   2
#define POWER_SETTINGS_ROOT      power_v2_settings_root

static SettingProvider* power_settings_provider_alloc(void) {
    return setting_provider_alloc(
        POWER_SETTINGS_FILE_PATH,
        POWER_SETTINGS_VERSION,
        power_settings_migrations,
        power_settings_migrations_count);
}

bool power_settings_reset(PowerSettings* settings) {
    SettingProvider* provider = power_settings_provider_alloc();
    bool is_successful = setting_provider_reset(provider, &POWER_SETTINGS_ROOT, settings);
    setting_provider_free(provider);

    return is_successful;
}

bool power_settings_load(PowerSettings* settings) {
    furi_check(settings);

    SettingProvider* provider = power_settings_provider_alloc();
    bool is_successful = setting_provider_load(provider, &POWER_SETTINGS_ROOT, settings);
    setting_provider_free(provider);

    return is_successful;
}

bool power_settings_save(const PowerSettings* settings) {
    furi_check(settings);

    SettingProvider* provider = power_settings_provider_alloc();
    bool is_successful = setting_provider_save(provider, &POWER_SETTINGS_ROOT, settings);
    setting_provider_free(provider);

    return is_successful;
}
