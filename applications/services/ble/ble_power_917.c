#include "ble_power_917.h"

#define TAG "BlePower"

static void ble_power_state_callback(const void* message, void* context) {
    furi_assert(context);
    Ble* instance = context;

    const PowerState* state = message;
    if(*state == PowerStateGoingToSleep) {
        furi_check(furi_mutex_acquire(instance->ble_lock, FuriWaitForever) == FuriStatusOk);
        instance->is_sleep_requested = true;
        ble_worker_stop();
        furi_check(furi_mutex_release(instance->ble_lock) == FuriStatusOk);
    }
}

// Callers must hold instance->ble_lock
void ble_power_subscribe(Ble* instance) {
    if(instance->power_sub == NULL) {
        Power* power = furi_record_open(RECORD_POWER);
        PowerState nwp_state;
        instance->power_sub = furi_state_get_subscribe(
            power_get_nwp_state(power), &nwp_state, ble_power_state_callback, instance);
        instance->is_sleep_requested = (nwp_state == PowerStateGoingToSleep);
    }
}
