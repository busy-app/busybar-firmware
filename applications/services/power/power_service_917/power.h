/**
 * @file power.h
 * @brief Si917 power service API.
 *
 * Manages the NWP (network co-processor) and sleep modes.
 *
 * All NWP users (e.g. Wifi, Bluetooth etc.) must wait for the
 * record (retrieved via `RECORD_POWER`) to become available.
 *
 * Additionally, the users that need to perform pre-sleep
 * deinitialisation must subscribe to this service's state
 * and perform the necessary procedures upon encountering
 * `PowerStateGoingToSleep` state.
 */
#pragma once

#include <core/state.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RECORD_POWER "power"

/** Power service instance (opaque) */
typedef struct Power Power;

/** Possible states of the Power service. */
typedef enum {
    PowerStateReady, /**< Normal operation, NWP is ready to use */
    PowerStateGoingToSleep, /**< The system is going down for sleep mode */
    PowerStateMax, /**< Special value for bounds checking */
} PowerState;

/**
 * @brief Get the service FuriState object.
 *
 * The underlying type of the state object is `PowerState`.
 *
 * @note When performing sleep-associated deinitialisation, subscribers
 *       must not return from the state callback until completion. This
 *       is critical for the sleep to work properly.
 *
 * @param[in] instance pointer to the Power instance
 * @returns pointer to the state object
 */
FuriState* power_get_nwp_state(Power* instance);

#ifdef __cplusplus
}
#endif
