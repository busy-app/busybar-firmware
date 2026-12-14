#include "low_power_i.h"

#define API_QUEUE_TIMEOUT_MS (1000)

static LowPowerStatus
    low_power_api_send_message(LowPower* instance, LowPowerApiMessage* message, bool nonblocking) {
    LowPowerStatus status;

    message->api_lock = nonblocking ? NULL : api_lock_alloc_locked();

    const FuriStatus queue_status = furi_message_queue_put(
        instance->api_queue, message, furi_ms_to_ticks(API_QUEUE_TIMEOUT_MS));

    if(queue_status == FuriStatusOk) {
        if(message->api_lock) {
            api_lock_wait_unlock_and_free(message->api_lock);
        }

        status = LowPowerStatusOk;

    } else {
        furi_check(queue_status == FuriStatusErrorTimeout);
        FURI_LOG_E(TAG, "Service is not responding, dropping request");

        if(message->api_lock) {
            api_lock_free(message->api_lock);
        }

        status = LowPowerStatusTimeout;
    }

    return status;
}

void low_power_lock_specific(LowPower* instance, LowPowerLockSelect select, bool nonblocking) {
    furi_assert(instance);
    LowPowerApiMessage message = {
        .type = LowPowerApiMessageTypeLock,
        .lock_select = select,
    };
    low_power_api_send_message(instance, &message, nonblocking);
}

void low_power_unlock_specific(LowPower* instance, LowPowerLockSelect select, bool nonblocking) {
    furi_assert(instance);
    LowPowerApiMessage message = {
        .type = LowPowerApiMessageTypeUnlock,
        .lock_select = select,
    };
    low_power_api_send_message(instance, &message, nonblocking);
}

void low_power_lock(LowPower* instance) {
    furi_check(instance);
    low_power_lock_specific(instance, LowPowerLockSelectSleep | LowPowerLockSelectStandby, false);
}

void low_power_unlock(LowPower* instance) {
    furi_check(instance);
    low_power_unlock_specific(
        instance, LowPowerLockSelectSleep | LowPowerLockSelectStandby, false);
}

LowPowerStatus low_power_get_sleep_settings(LowPower* instance, LowPowerSleepSettings* settings) {
    furi_check(instance);
    LowPowerApiMessage message = {
        .type = LowPowerApiMessageTypeGetSleepSettings,
        .sleep_settings = settings,
    };
    return low_power_api_send_message(instance, &message, false);
}

LowPowerStatus low_power_set_sleep_settings(LowPower* instance, LowPowerSleepSettings* settings) {
    furi_check(instance);
    LowPowerApiMessage message = {
        .type = LowPowerApiMessageTypeSetSleepSettings,
        .sleep_settings = settings,
    };
    return low_power_api_send_message(instance, &message, false);
}
