/**
 * @file power.h
 * @brief Power management service API.
 */
#pragma once

#include <furi.h>
#include <stdint.h>
#include <stdbool.h>
#include <drivers/bq25798/bq25798.h>

typedef struct Power Power;

#define RECORD_POWER "power"

#define POWER_CHARGE_CURRENT_MAX 1500 // TODO: was 3300
#define POWER_CHARGE_VOLTAGE     4200
#define POWER_PERCENT_HYSTERESIS (3)
#define POWER_PERCENT_LOW        (15)
#define POWER_PERCENT_CRITICAL   (5)

#if defined(SRV_STORAGE)
#include <storage/storage.h>
#define POWER_FACTORY_BAT_CAL BACKUP_PATH("recovery/resources/power/factory.bat_cal")
#else
#define POWER_FACTORY_BAT_CAL ""
#endif

typedef enum {
    PowerRebootHardware, // Hardware power reboot using charger
    PowerRebootNormal, // Reboot U5 + 917
    PowerRebootNormalU5, // Reboot U5 only
    PowerRebootNormal917, // Reboot 917 only
    PowerRebootDfuU5, // Reboot U5 to DFU
    PowerRebootDfu917, // Reboot 917 to DFU
} PowerRebootMode;

/**
 * @brief Battery charge limit presets.
 *
 * @note @c PowerChargeLimitDebug must not be trivially settable by users.
 */
typedef enum {
    PowerChargeLimitFull, /**< No limit, charge the battery fully */
    PowerChargeLimitLimited, /**< Reduced charge level to prolong battery life */
    PowerChargeLimitDebug, /**< Special value that prevents firmware updates */
    PowerChargeLimitMax, /**< Special value for bounds checking */
} PowerChargeLimit;

typedef enum {
    PowerEventBatteryNormalStart,
    PowerEventBatteryNormalStop,
    PowerEventBatteryLowStart,
    PowerEventBatteryLowStop,
    PowerEventBatteryCriticalStart,
    PowerEventBatteryCriticalStop,
    PowerEventBatteryNotPresent,
    PowerEventBatteryPresent,
    PowerEventChargingStateUpdate,
    PowerEventChargeAmountUpdate,
    PowerEventUsbConnectionStateUpdate,
    PowerEventShutdown,
} PowerEventType;

typedef struct {
    PowerEventType type;
} PowerEvent;

typedef struct {
    bool is_charging;
    bool is_full_charged;
    bool charge_enabled;
    uint8_t charge;

    int32_t current_battery;
    uint32_t current_usb;

    float voltage_battery;
    float voltage_usb;

    float temperature_charger;
    float temperature_battery;

    uint32_t charge_ilim_usb;
    uint32_t charge_ilim_battery;
    uint32_t charge_level_limit;

    struct {
        Bq25798ChargerStatus charger_status;
        Bq25798ChargerFault charger_fault;
    } debug;
} PowerInfo;

typedef struct {
    uint8_t cap_number;
    uint8_t cc_line;
    uint8_t cap_id;
    uint32_t voltage_set;
    uint32_t current_max;
    uint32_t passive_mode_current;
    struct {
        uint32_t voltage_min;
        uint32_t voltage_max;
        uint32_t current_max;
        uint8_t pdo_id;
        bool is_fixed;
    } cap[7];
} PowerPdInfo;

FuriPubSub* power_get_pubsub(Power* power);
bool power_off(Power* power);
void power_reboot(Power* power, PowerRebootMode mode);
#if defined(SRV_INTERCOM)
void power_deep_sleep(Power* power);
#endif
bool power_is_usb_connected(Power* power);
bool power_is_battery_ready(Power* power);
void power_get_info(Power* power, PowerInfo* info);
void power_charge_enable(Power* power, bool enable);

/**
 * @brief Set and persistently save the battery charge limit.
 *
 * The charger is turned on or off immediately, depending on the current charge level.
 *
 * @param[in,out] power Power service instance
 * @param[in] charge_limit charge limit preset to be applied
 */
void power_set_charge_limit(Power* power, PowerChargeLimit charge_limit);

/**
 * @brief Get the current battery charge limit.
 *
 * @param[in] power Power service instance
 * @returns Current charge limit preset. Can be @c PowerChargeLimitDebug if it was set via the CLI.
 */
PowerChargeLimit power_get_charge_limit(Power* power);

/**
 * @brief Convert a charge limit preset to the corresponding charge level.
 *
 * @param[in] charge_limit charge limit preset to be converted
 * @returns Battery charge level in percent
 */
uint8_t power_charge_limit_to_percent(PowerChargeLimit charge_limit);

void power_set_charge_current(Power* power, uint32_t current_ma);
void power_get_pd_info(Power* power, PowerPdInfo* info);
void power_set_pd_mode(Power* power, uint32_t voltage_mv);

/**
 * @brief Loads battery calibration profile from the specified path.
 * 
 * The default one is `POWER_FACTORY_BAT_CAL`.
 * 
 * This is a no-op if `Storage` is not compiled in.
 */
void power_load_bat_cal(Power* power, const char* path);

// TODO: internal API
void power_on_usb_pd_update(Power* power, uint32_t voltage, uint32_t current);

float power_get_temperature_battery_celsius(float temperature_battery);

/**
 * @brief Dynamic power state info structure accessed via @c power_get_state.
 */
typedef struct {
    bool is_usb_connected; //<! Whether the device is currently receiving power via USB
    // TODO: the future refactoring of the Power service should fully migrate `PowerInfo` and `PowerEvent` to this structure.
} PowerState;

/**
 * @brief Gets the @c FuriState object containing @c PowerState.
 * 
 * @param[in] power Power service instance
 * 
 * @returns Dynamic @c FuriState object containing @c PowerState structure.
 */
FuriState* power_get_state(Power* power);
