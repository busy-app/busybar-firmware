#include "low_power_i.h"

#define API_QUEUE_TIMEOUT_MS (1000)

static LowPowerStatus
    low_power_api_send_message_async(LowPower* instance, const LowPowerApiMessage* message) {
    LowPowerStatus status = LowPowerStatusOk;

    const FuriStatus queue_status = furi_message_queue_put(
        instance->api_queue, message, furi_ms_to_ticks(API_QUEUE_TIMEOUT_MS));

    if(queue_status != FuriStatusOk) {
        furi_check(queue_status == FuriStatusErrorTimeout);
        FURI_LOG_E(TAG, "Service is not responding, dropping request");
        status = LowPowerStatusTimeout;
    }

    return status;
}

static LowPowerStatus low_power_api_send_message(LowPower* instance, LowPowerApiMessage* message) {
    message->api_lock = api_lock_alloc_locked();

    const LowPowerStatus status = low_power_api_send_message_async(instance, message);

    if(status == LowPowerStatusOk) {
        api_lock_wait_unlock_and_free(message->api_lock);
    } else {
        api_lock_free(message->api_lock);
    }

    return status;
}

void low_power_lock(LowPower* instance) {
    furi_check(instance);
    const LowPowerApiMessage message = {
        .type = LowPowerApiMessageTypeLock,
    };
    low_power_api_send_message_async(instance, &message);
}

void low_power_unlock(LowPower* instance) {
    furi_check(instance);
    const LowPowerApiMessage message = {
        .type = LowPowerApiMessageTypeUnlock,
    };
    low_power_api_send_message_async(instance, &message);
}

LowPowerStatus low_power_get_sleep_settings(LowPower* instance, LowPowerSleepSettings* settings) {
    furi_check(instance);
    furi_check(settings);
    LowPowerApiMessage message = {
        .type = LowPowerApiMessageTypeGetSleepSettings,
        .sleep_settings = settings,
    };
    return low_power_api_send_message(instance, &message);
}

LowPowerStatus low_power_set_sleep_settings(LowPower* instance, LowPowerSleepSettings* settings) {
    furi_check(instance);
    furi_check(settings);
    LowPowerApiMessage message = {
        .type = LowPowerApiMessageTypeSetSleepSettings,
        .sleep_settings = settings,
    };
    return low_power_api_send_message(instance, &message);
}
