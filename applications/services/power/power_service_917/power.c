#include "power.h"
#include "../power_intercom_i.h"

#include <furi_hal_power.h>

#include <intercom/intercom.h>

#include <sl_net.h>

#include "wifi_config.h"

#define TAG "Power"

typedef enum {
    PowerCustomEventSleep = 1UL << 0,
} PowerCustomEvent;

struct Power {
    FuriEventLoop* event_loop;
    Intercom* intercom;
    IntercomChannel* intercom_channel;
};

static void power_init_nwp(void) {
    const sl_status_t status =
        sl_net_init(SL_NET_WIFI_CLIENT_INTERFACE, &wifi_config_client, NULL, NULL);

    if(status != SL_STATUS_OK) {
        FURI_LOG_E(TAG, "Failed to initialise NWP: 0x%lX", status);
    }
}

static void power_deep_sleep(void) {
    FURI_LOG_I(TAG, "Resetting to enter deep sleep");
    furi_hal_power_reset_to_deep_sleep();
}

static void power_custom_event_callback(uint32_t events, void* context) {
    UNUSED(context);

    if(events & PowerCustomEventSleep) {
        power_deep_sleep();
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

    furi_event_loop_set_custom_event_callback(
        instance->event_loop, power_custom_event_callback, instance);

    power_init_nwp();

    instance->intercom = furi_record_open(RECORD_INTERCOM);
    instance->intercom_channel = intercom_channel_open(
        instance->intercom, IntercomChannelIdPower, power_intercom_rx_callback, instance);

    furi_record_create(RECORD_POWER, instance);

    return instance;
}

int32_t power_srv(void* arg) {
    UNUSED(arg);

    Power* instance = power_alloc();
    furi_event_loop_run(instance->event_loop);

    return 0;
}
