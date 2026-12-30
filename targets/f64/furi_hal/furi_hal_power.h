/**
 * @file furi_hal_power.h
 * Power HAL API
 */
#pragma once

#include "furi_hal_gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

void furi_hal_power_reset(void);

/**
 * @brief Resets the whole chip (both M4 and NWP) and requests deep sleep on the next boot.
 *
 * The reset drops all connections and pending NWP commands, so no prior
 * deinitialisation is needed.
 *
 * The request is stored in a register that survives the reset. The startup code must
 * consume it using `furi_hal_power_take_deep_sleep_request()`.
 */
FURI_NORETURN void furi_hal_power_reset_to_deep_sleep(void);

/**
 * @brief Checks whether deep sleep was requested before the reset and clears the request.
 *
 * @returns @c true if the system must go to deep sleep instead of starting up,
 *          @c false otherwise (always the case on subsequent calls)
 */
bool furi_hal_power_take_deep_sleep_request(void);

/**
 * @brief Starts the NWP with the sole purpose of putting it to sleep.
 *
 * The NWP only accepts sleep requests after having been initialised.
 *
 * @warning Must not be used if any services are running. After calling this function, the only
 *          valid options are `furi_hal_power_deep_sleep()` and `furi_hal_power_reset()`.
 *
 * @returns @c true on success, @c false otherwise
 */
bool furi_hal_power_init_nwp_for_deep_sleep(void);

/**
 * @brief Clears the list of wakeup sources.
 * 
 * Call this function prior to others in the `sleep_wakeup_*` family.
 * 
 * The system will always wake up from the reset signal.
 */
void furi_hal_power_sleep_wakeup_clear(void);

/**
 * @brief Adds a GPIO wakeup source for deep sleep.
 * 
 * Call this function in between `sleep_wakeup_clear` and `deep_sleep`.
 * 
 * @param[in] wakeup_pin GPIO pin that will trigger a wakeup. Must be in the
 *                       UULP power domain (`GpioTypeUulp` type).
 * @param[in] wakeup_condition The signal edge that the chip will listen for.
 */
void furi_hal_power_sleep_wakeup_gpio(const GpioPin* wakeup_pin, GpioCondition wakeup_condition);

/**
 * @brief Puts the chip into the lowest power sleep mode.
 * 
 * Use the `sleep_wakeup_*` function family to configure wakeup sources prior to
 * calling `deep_sleep`.
 * 
 * After one of the sources gets triggered, the chip wakes up and Cortex-M4
 * (our core) starts executing code at the reset vector.
 */
FURI_NORETURN void furi_hal_power_deep_sleep(void);

#ifdef __cplusplus
}
#endif
