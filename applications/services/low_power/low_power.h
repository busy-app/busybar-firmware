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

/** LowPower service opaque type. */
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
 * @brief Prevent the system from entering low power mode.
 *
 * Calling this function increases the lock count. Lock count > 0
 * prevents the system from entering the low power mode.
 *
 * This function is asynchronous. It will return as soon as the
 * lock request has been successfully enqueued or the timeout has expired.
 *
 * @warning If the timeout expires (e.g. service is not responding),
 *          the request will be dropped and an error will be logged.
 *
 * @param[in] instance LowPower service instance
 */
void low_power_lock(LowPower* instance);

/**
 * @brief Allow the system to enter low power mode.
 *
 * Calling this function decreases the lock count. Lock count == 0
 * allows the system to enter the low power mode.
 *
 * This function is asynchronous. It will return as soon as the
 * lock request has been successfully enqueued or the timeout has expired.
 *
 * @warning If the timeout expires (e.g. service is not responding),
 *          the request will be dropped and an error will be logged.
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
