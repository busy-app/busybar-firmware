/**
 * @file low_power_common.h
 * @brief Common types for the LowPower service.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Low-power sleep mode
 */
typedef enum {
    /** Enter sleep mode after locks have been lifted and a set time expires */
    LowPowerModeSleepAfterHoldoff,
    /** Never enter sleep mode */
    LowPowerModeDisabled,
    LowPowerModeMAX,
} LowPowerMode;

/**
 * @brief Complete low-power sleep settings structure
 */
typedef struct {
    /** See @c LowPowerMode */
    LowPowerMode mode;
    /** Number of OS ticks to wait after all locks have been lifted before
      * entering sleep (for `LowPowerModeSleepAfterHoldoff`) */
    uint32_t holdoff_duration;
} LowPowerSleepSettings;

#ifdef __cplusplus
}
#endif
