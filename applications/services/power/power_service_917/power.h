/**
 * @file power.h
 * @brief Si917 power service API.
 *
 * Manages the NWP (network co-processor) and sleep modes.
 *
 * All NWP users (e.g. Wifi, Bluetooth etc.) must wait for the
 * record (retrieved via `RECORD_POWER`) to become available.
 *
 * No deinitialisation is necessary before sleep: the service resets
 * the whole chip and enters sleep mode early in the next boot.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#define RECORD_POWER "power"

/** Power service instance (opaque) */
typedef struct Power Power;

#ifdef __cplusplus
}
#endif
