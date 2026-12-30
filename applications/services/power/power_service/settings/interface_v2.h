#pragma once

#include <setting_provider.h>

#include "../power.h"

typedef enum {
    PowerSettingV2IdxChargeLimit,
    PowerSettingV2IdxMax,
} PowerSettingV2Idx;

typedef struct {
    PowerChargeLimit charge_limit;
} PowerSettingsV2;

extern const SettingProviderSetting power_v2_settings_root;
