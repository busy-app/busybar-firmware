#include "power.h"
#include "../power_intercom_i.h"

#include <furi_hal_power.h>
#include <furi_hal_resources.h>

#include <intercom/intercom.h>

#include <sl_net.h>

#include "wifi_config.h"

#define TAG "Power"

typedef enum {
    PowerCustomEventSleep = 1UL << 0,
} PowerCustomEvent;

struct Power {
    FuriEventLoop* event_loop;
    FuriState* nwp_state;
    Intercom* intercom;
    IntercomChannel* intercom_channel;
};

static void power_set_state(Power* instance, PowerState new_state) {
    with_furi_state(instance->nwp_state, PowerState * state, { *state = new_state; });
}

static void power_init_nwp(void) {
    const sl_status_t status =
        sl_net_init(SL_NET_WIFI_CLIENT_INTERFACE, &wifi_config_client, NULL, NULL);

    if(status != SL_STATUS_OK) {
        FURI_LOG_E(TAG, "Failed to initialise NWP: 0x%lX", status);
    }
}

static void power_deep_sleep(Power* instance) {
    FURI_LOG_I(TAG, "Going to deep sleep with wakeup on mode switch out of OFF position");

    intercom_disconnect(instance->intercom);

    /* This will make the subscribers perform
     * the necessary teardown before sleep */
    power_set_state(instance, PowerStateGoingToSleep);

    furi_hal_power_sleep_wakeup_clear();
    furi_hal_power_sleep_wakeup_gpio(&gpio_sw_off, GpioConditionRise);

    /* Moving the mode switch out of OFF position after the wakeup GPIO
     * was set up but before going to sleep will prevent the CPU from
     * waking up, so it is reset instead if this situation occurs */
    const bool is_mode_switch_moved = furi_hal_gpio_read(&gpio_sw_off);

    if(is_mode_switch_moved) {
        FURI_LOG_I(TAG, "Mode switch left OFF position, resetting instead");
        furi_hal_power_reset();
    }

    furi_hal_power_deep_sleep();
}

static void power_custom_event_callback(uint32_t events, void* context) {
    furi_assert(context);
    Power* instance = context;

    if(events & PowerCustomEventSleep) {
        power_deep_sleep(instance);
    }
}

static void power_intercom_rx_callback(const void* data, size_t data_size, void* context) {
    furi_assert(context);
    Power* instance = context;

    furi_check(data_size == sizeof(PowerIntercomMessage));
    const PowerIntercomMessage* message = data;

    if(message->type == PowerIntercomMessageTypeDeepSleep) {
        furi_event_loop_set_custom_event(instance->event_loop, PowerCustomEventSleep);
    } else {
        FURI_LOG_W(TAG, "Unknown intercom message: %d", message->type);
    }
}

static Power* power_alloc(void) {
    Power* instance = malloc(sizeof(Power));

    instance->event_loop = furi_event_loop_alloc();
    instance->nwp_state = furi_state_alloc(sizeof(PowerState));

    furi_event_loop_set_custom_event_callback(
        instance->event_loop, power_custom_event_callback, instance);

    power_init_nwp();
    power_set_state(instance, PowerStateReady);

    instance->intercom = furi_record_open(RECORD_INTERCOM);
    instance->intercom_channel = intercom_channel_open(
        instance->intercom, IntercomChannelIdPower, power_intercom_rx_callback, instance);

    furi_record_create(RECORD_POWER, instance);

    return instance;
}

FuriState* power_get_nwp_state(Power* instance) {
    furi_check(instance);
    return instance->nwp_state;
}

int32_t power_srv(void* arg) {
    UNUSED(arg);

    Power* instance = power_alloc();
    furi_event_loop_run(instance->event_loop);

    return 0;
}
