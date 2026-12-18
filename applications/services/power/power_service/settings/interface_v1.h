#pragma once

#include <setting_provider.h>

typedef enum {
    PowerSettingV1IdxChargeLimit,

    PowerSettingV1IdxMAX,
} PowerSettingV1Idx;

typedef struct {
    int charge_limit; //<! Battery charge limit (%)
} PowerSettingsV1;

extern const SettingProviderSetting power_v1_settings_root;
