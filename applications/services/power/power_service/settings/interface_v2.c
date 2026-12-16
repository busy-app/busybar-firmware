#include "interface_v2.h"

static const PowerChargeLimit power_v2_default_charge_limit = PowerChargeLimitFull;

static const char* const power_v2_charge_limit_string_map[] = {
    [PowerChargeLimitFull] = "full",
    [PowerChargeLimitLimited] = "limited",
    [PowerChargeLimitDebug] = "debug",
};

static_assert(COUNT_OF(power_v2_charge_limit_string_map) == PowerChargeLimitMax);

static const SettingProviderSetting power_v2_settings[] = {
    [PowerSettingV2IdxChargeLimit] =
        {
            .name = "charge_limit",
            .interface =
                &(const SettingProviderEnumInterface){
                    .string_map = power_v2_charge_limit_string_map,
                    .string_map_length = COUNT_OF(power_v2_charge_limit_string_map),
                    .type_size = sizeof(PowerChargeLimit),
                    .default_value = &power_v2_default_charge_limit,
                },
            .field_offset = offsetof(PowerSettingsV2, charge_limit),
            .type = SettingProviderSettingTypeEnum,
        },
};

static_assert(COUNT_OF(power_v2_settings) == PowerSettingV2IdxMax);

const SettingProviderSetting power_v2_settings_root = {
    .name = NULL,
    .interface =
        &(const SettingProviderStructInterface){
            .inner_settings = power_v2_settings,
            .inner_settings_count = COUNT_OF(power_v2_settings),
        },
    .field_offset = 0,
    .type = SettingProviderSettingTypeStruct,
};
