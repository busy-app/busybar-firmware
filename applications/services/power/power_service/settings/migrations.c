#include "migrations.h"

#include "interface_v1.h"
#include "interface_v2.h"

#define POWER_SETTINGS_V1_CHARGE_LIMIT_FULL (100)

typedef enum {
    PowerSettingsMigrationIdxV1V2,
    PowerSettingsMigrationIdxMax,
} PowerSettingsMigrationIdx;

static bool power_settings_migration_v1_v2_callback(SettingProvider* provider) {
    furi_assert(provider);

    bool success = false;

    do {
        PowerSettingsV1 settings_v1;
        if(!setting_provider_load(provider, &power_v1_settings_root, &settings_v1)) {
            break;
        }

        const bool is_full = settings_v1.charge_limit == POWER_SETTINGS_V1_CHARGE_LIMIT_FULL;
        const PowerSettingsV2 settings_v2 = {
            .charge_limit = is_full ? PowerChargeLimitFull : PowerChargeLimitLimited,
        };

        if(!setting_provider_save(provider, &power_v2_settings_root, &settings_v2)) {
            break;
        }

        success = true;
    } while(false);

    return success;
}

const SettingProviderMigration power_settings_migrations[] = {
    [PowerSettingsMigrationIdxV1V2] =
        {
            .target_version = 2,
            .migrate_callback = power_settings_migration_v1_v2_callback,
        },
};

static_assert(COUNT_OF(power_settings_migrations) == PowerSettingsMigrationIdxMax);

const size_t power_settings_migrations_count = COUNT_OF(power_settings_migrations);
