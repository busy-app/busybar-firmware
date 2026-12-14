/**
 * @file low_power.h
 * @brief Low power mode API.
 */
#pragma once

#include "low_power_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RECORD_LOW_POWER "low_power"

typedef struct LowPower LowPower;

/**
 * @brief LowPower API call status.
 */
typedef enum {
    LowPowerStatusOk, /**< Operation was completed successfully */
    LowPowerStatusTimeout, /**< Operation was taking too long */
    LowPowerStatusMax, /**< Special value for bounds checking */
} LowPowerStatus;

/**
 * @brief Lock low power mode entry.
 *
 * @param[in] instance LowPower service instance
 */
void low_power_lock(LowPower* instance);

/**
 * @brief Unlock low power mode entry. If nobody else is locking entry either,
 * wait for the holdoff period to pass (see
 * @c low_power_set_sleep_holdoff_duration) and enter low power mode.
 *
 * @param[in] instance LowPower service instance
 */
void low_power_unlock(LowPower* instance);

/**
 * @brief Get the sleep settings
 * 
 * @param[in] instance LowPower service instance
 * @param[out] settings Sleep settings structure
 * @returns @c LowPowerStatusOk on success, any other LowPowerStatus on failure
 */
LowPowerStatus low_power_get_sleep_settings(LowPower* instance, LowPowerSleepSettings* settings);

/**
 * @brief Set the sleep settings
 * 
 * @param[in] instance LowPower service instance
 * @param[in] settings Sleep settings structure
 * @returns @c LowPowerStatusOk on success, any other LowPowerStatus on failure
 */
LowPowerStatus low_power_set_sleep_settings(LowPower* instance, LowPowerSleepSettings* settings);

#ifdef __cplusplus
}
#endif
