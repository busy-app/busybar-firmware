#include "wifi_backend_i.h"

#include <sl_net.h>
#include <sl_wifi.h>
#include <sli_wifi_utility.h>
#include <sl_si91x_driver.h>
#include <sl_wifi_callback_framework.h>

#include "wifi_config.h"
#include "wifi_backend_util.h"

#define EVENT_QUEUE_SIZE       16
#define EVENT_QUEUE_TIMEOUT_MS 200

#define REQUEST_QUEUE_SIZE 1

#define NUM_CONNECTION_ATTEMPTS 3
#define SCAN_INTERVAL_S         5
#define BEACON_MISSED_COUNT     40

#define STATE_CODE_UPPER_MASK 0xF0
#define REASON_CODE_MSB_MASK  0x7F

#define STATE_CODE_UNSPECIFIED  0x00
#define STATE_CODE_ASSOCIATED   0x80
#define STATE_CODE_DEASSOCIATED 0x90

#define REASON_CODE_UNSPECIFIED  0x00
#define REASON_CODE_NO_RESPONSE  0x01
#define REASON_CODE_ASSOC_DENIAL 0x02
#define REASON_CODE_AP_NOT_FOUND 0x03
#define REASON_CODE_DEAUTH_USER  0x06
#define REASON_CODE_KEY_FAILURE  0x08
#define REASON_CODE_BEACON_LOSS  0x10
#define REASON_CODE_UNKNOWN_ERR  0x0F

#define INFO_TIMER_PERIOD_MS (15 * 1000)

#define SCAN_MAX_RESULTS_SIZE (sizeof(sl_wifi_extended_scan_result_t) * SCAN_MAX_RESULTS)

typedef sl_status_t (
    *WifiRequestHandler)(Wifi* instance, const WifiRequest* request, WifiResponse* response);

static const WifiRequestHandler wifi_request_handlers[WifiRequestTypeMax];

static inline void wifi_send_response(Wifi* instance, const WifiResponse* response) {
    const size_t tx_size = intercom_tx(
        instance->intercom_ch_control, response, sizeof(WifiResponse), FuriWaitForever);
    furi_check(tx_size == sizeof(WifiResponse));
}

static void wifi_backend_info_callback(void* context) {
    furi_assert(context);
    Wifi* instance = context;

    WifiResponse response = {
        .type = WifiRequestTypeBackendInfo,
    };

    sl_status_t status;

    do {
        WifiBackendInfo* backend_info = &response.backend_info;
        backend_info->state = instance->state;

        if(instance->state != WifiBackendStateConnected) {
            status = SL_STATUS_OK;
            break;
        }

        sl_wifi_interface_info_t wl_info;

        status = sl_wifi_get_interface_info(SL_WIFI_CLIENT_2_4GHZ_INTERFACE, &wl_info);

        if(status != SL_STATUS_OK) {
            FURI_LOG_E(TAG, "Failed to get wireless info: %lX", status);
            break;
        }

        int32_t rssi;
        status = sl_wifi_get_signal_strength(SL_WIFI_CLIENT_2_4GHZ_INTERFACE, &rssi);

        if(status != SL_STATUS_OK) {
            FURI_LOG_E(TAG, "Failed to get RSSI: %lX", status);
            break;
        }

        memcpy(backend_info->bssid, wl_info.bssid, HW_ADDRESS_LEN);
        backend_info->channel = wl_info.channel_number;
        backend_info->rssi = rssi;

    } while(false);

    response.status = wifi_decode_sl_status(status);

    wifi_send_response(instance, &response);
}

static inline void wifi_set_state(Wifi* instance, WifiBackendState state) {
    if(state != instance->state) {
        instance->state = state;
        furi_pubsub_publish(instance->event_pubsub, &instance->state);
    }
}

static sl_status_t wifi_disconnect(Wifi* instance) {
    sl_status_t status;

    do {
        status = sl_net_down(SL_NET_WIFI_CLIENT_INTERFACE);

        if(status != SL_STATUS_OK) {
            FURI_LOG_E(TAG, "Failed to bring Wifi interface DOWN: %lX", status);
            break;
        }

        wifi_set_state(instance, WifiBackendStateDisconnected);

    } while(false);

    return status;
}

static sl_status_t
    wifi_init_request_handler(Wifi* instance, const WifiRequest* request, WifiResponse* response) {
    UNUSED(instance);
    UNUSED(request);

    FURI_LOG_D(TAG, "Init");

    const sl_status_t status =
        sl_wifi_get_mac_address(SL_WIFI_CLIENT_INTERFACE, (sl_mac_address_t*)response->hw_address);

    if(status != SL_STATUS_OK) {
        FURI_LOG_E(TAG, "Failed to get MAC address: %lX", status);
    }

    return status;
}

static sl_status_t
    wifi_scan_request_handler(Wifi* instance, const WifiRequest* request, WifiResponse* response) {
    UNUSED(instance);
    UNUSED(request);
    UNUSED(response);

    FURI_LOG_D(TAG, "Scan");

    sl_wifi_scan_configuration_t wifi_scan_configuration = default_wifi_scan_configuration;
    wifi_scan_configuration.type = SL_WIFI_SCAN_TYPE_EXTENDED;

    const sl_status_t status =
        sl_wifi_start_scan(SL_WIFI_CLIENT_2_4GHZ_INTERFACE, NULL, &wifi_scan_configuration);

    if(status != SL_STATUS_IN_PROGRESS) {
        FURI_LOG_E(TAG, "Failed to initiate scan: %lX", status);
    } else {
        instance->is_scan_in_progress = true;
    }

    return status;
}

static sl_status_t wifi_connect_request_handler(
    Wifi* instance,
    const WifiRequest* request,
    WifiResponse* response) {
    UNUSED(response);

    FURI_LOG_D(TAG, "Connect");

    sl_status_t status;

    do {
        const WifiCredentials* credentials = &request->connect_request.credentials;
        const WifiSecurityMode security_mode = credentials->security_mode;

        // Initialise client profile
        sl_net_wifi_client_profile_t profile = {
            .config =
                {
                    .security = wifi_encode_security_mode(security_mode),
                    .credential_id = wifi_get_credential_id(security_mode),
                },
        };

        wifi_encode_ssid(&profile.config.ssid, credentials->ssid);

        // Set profile
        status = sl_net_set_profile(
            SL_NET_WIFI_CLIENT_INTERFACE, SL_NET_DEFAULT_WIFI_CLIENT_PROFILE_ID, &profile);

        if(status != SL_STATUS_OK) {
            FURI_LOG_E(TAG, "Failed to set Wifi profile: %lX", status);
            break;
        }

        if(security_mode != WifiSecurityModeOpen) {
            status = sl_net_set_credential(
                wifi_get_credential_id(security_mode),
                // TODO: Other passphrase types than PSK?
                SL_NET_WIFI_PSK,
                credentials->passphrase,
                strlen(credentials->passphrase));

            if(status != SL_STATUS_OK) {
                FURI_LOG_E(TAG, "Failed to set Wifi passphrase: %lX", status);
                break;
            }
        }

        // Connect to the network
        for(uint32_t i = 0; i < NUM_CONNECTION_ATTEMPTS; ++i) {
            status =
                sl_net_up(SL_NET_WIFI_CLIENT_INTERFACE, SL_NET_DEFAULT_WIFI_CLIENT_PROFILE_ID);

            if(status == SL_STATUS_OK) {
                break;
            }

            if(i < NUM_CONNECTION_ATTEMPTS) {
                furi_delay_ms(250);
            }
        }

        if(status != SL_STATUS_OK) {
            FURI_LOG_E(TAG, "Failed to bring Wifi interface UP: %lX", status);
            break;
        }

        wifi_set_state(instance, WifiBackendStateConnected);

    } while(false);

    return status;
}

static sl_status_t wifi_disconnect_request_handler(
    Wifi* instance,
    const WifiRequest* request,
    WifiResponse* response) {
    UNUSED(request);
    UNUSED(response);

    FURI_LOG_D(TAG, "Disconnect");
    return wifi_disconnect(instance);
}

static void wifi_intercom_rx_callback(const void* data, size_t data_size, void* context) {
    furi_assert(context);
    furi_assert(data_size == sizeof(WifiRequest));

    Wifi* instance = context;

    const WifiRequest* request = data;
    furi_check(furi_message_queue_put(instance->request_queue, request, 0) == FuriStatusOk);
}

static void wifi_net_intercom_rx_callback(const void* data, size_t data_size, void* context) {
    furi_assert(context);
    Wifi* instance = context;

    const sl_status_t status =
        sl_wifi_send_raw_data_frame(SL_WIFI_CLIENT_INTERFACE, data, data_size);

    if(status != SL_STATUS_OK) {
        ++instance->tx_drop_count;
        FURI_LOG_W(
            TAG, "TX: Dropped packet (%lu total), reason: 0x%lX", instance->tx_drop_count, status);
    }
}

static sl_status_t wifi_get_stored_scan_results(WifiScanResults* results_out) {
    uint16_t results_count = 0;
    sl_wifi_extended_scan_result_t* scan_results = malloc(SCAN_MAX_RESULTS_SIZE);

    sl_wifi_extended_scan_result_parameters_t params = {
        .scan_results = scan_results,
        .array_length = SCAN_MAX_RESULTS,
        .result_count = &results_count,
    };

    sl_status_t status = sl_wifi_get_stored_scan_results(SL_WIFI_CLIENT_2_4GHZ_INTERFACE, &params);

    if(status == SL_STATUS_OK) {
        results_count = MIN(results_count, SCAN_MAX_RESULTS);

        for(uint16_t i = 0; i < results_count; ++i) {
            const sl_wifi_extended_scan_result_t* result_in = &scan_results[i];
            WifiScanResult* result_out = &results_out->data[i];

            strlcpy(result_out->ssid, (const char*)result_in->ssid, SSID_MAX_LEN);
            result_out->security_mode = wifi_decode_security_mode(result_in->security_mode);
            result_out->rssi = result_in->rssi;
        }
    }

    results_out->count = results_count;

    sli_wifi_flush_scan_results_database();
    free(scan_results);

    return status;
}

static void wifi_scan_finished_event_handler(Wifi* instance, const WifiScanFinishedEvent* event) {
    if(!instance->is_scan_in_progress) {
        FURI_LOG_W(TAG, "BUG: Unexpected scan response from NWP");
        return;
    }

    instance->is_scan_in_progress = false;

    WifiResponse response = {
        .type = WifiRequestTypeScan,
    };

    sl_status_t status = event->status;

    if(status == SL_STATUS_OK) {
        WifiScanResults* scan_results = &response.scan_results;
        status = wifi_get_stored_scan_results(scan_results);
    } else {
        FURI_LOG_E(TAG, "Scan finished with error: 0x%lX", status);
    }

    response.status = wifi_decode_sl_status(status);

    wifi_send_response(instance, &response);
}

static void wifi_start_info_polling(Wifi* instance) {
    furi_event_loop_timer_start(instance->info_timer, INFO_TIMER_PERIOD_MS);
    furi_event_loop_pend_callback(instance->event_loop, wifi_backend_info_callback, instance);
}

static void wifi_stop_info_polling(Wifi* instance) {
    furi_event_loop_timer_stop(instance->info_timer);
    furi_event_loop_pend_callback(instance->event_loop, wifi_backend_info_callback, instance);
}

static bool wifi_start_reconnecting(Wifi* instance) {
    bool is_handled = false;

    if(instance->state == WifiBackendStateConnected) {
        wifi_set_state(instance, WifiBackendStateReconnecting);
        wifi_net_tcpip_netif_down(instance);
        is_handled = true;
    }

    return is_handled;
}

static void wifi_log_unhandled_reason_code(uint8_t state_code, uint8_t reason_code) {
    FURI_LOG_W(TAG, "Unhandled module state 0x%hhX | 0x%hhX", state_code, reason_code);
}

static void wifi_module_stats_event_handler(Wifi* instance, const WifiModuleStatsEvent* event) {
    const uint8_t state_code = event->state_code & STATE_CODE_UPPER_MASK;
    const uint8_t reason_code = event->reason_code & REASON_CODE_MSB_MASK;

    if(state_code == STATE_CODE_ASSOCIATED) {
        if(instance->state == WifiBackendStateReconnecting) {
            wifi_net_tcpip_netif_up(instance);
            wifi_set_state(instance, WifiBackendStateConnected);

            wifi_start_info_polling(instance);

        } else if(instance->state == WifiBackendStateDisconnected) {
            FURI_LOG_W(TAG, "Association while disconnected, bringing interface down");
            wifi_disconnect(instance);

        } else {
            wifi_start_info_polling(instance);
        }

    } else if(state_code == STATE_CODE_DEASSOCIATED) {
        if(reason_code == REASON_CODE_DEAUTH_USER) {
            if(instance->state != WifiBackendStateDisconnected) {
                FURI_LOG_W(TAG, "Deassociation by user request while disconnected");
            }

        } else if(reason_code == REASON_CODE_NO_RESPONSE || reason_code == REASON_CODE_BEACON_LOSS) {
            wifi_start_reconnecting(instance);

            FURI_LOG_D(TAG, "No response from AP, current state: %d", instance->state);

        } else if(reason_code == REASON_CODE_AP_NOT_FOUND) {
            /* Nothing, NWP keeps trying to rejoin indefinitely */
            FURI_LOG_D(TAG, "AP not found, current state: %d", instance->state);

        } else if(reason_code == REASON_CODE_ASSOC_DENIAL || reason_code == REASON_CODE_KEY_FAILURE) {
            if(instance->state == WifiBackendStateReconnecting) {
                wifi_disconnect(instance);

                FURI_LOG_W(TAG, "AP credentials were changed, disconnecting");

            } else {
                FURI_LOG_T(TAG, "Authentication error");
            }

        } else if(reason_code == REASON_CODE_UNKNOWN_ERR) {
            if(instance->state != WifiBackendStateDisconnected) {
                FURI_LOG_W(TAG, "Unknown error while connected/reconnecting");
            }

        } else {
            wifi_start_reconnecting(instance);

            wifi_log_unhandled_reason_code(state_code, reason_code);
        }

        wifi_stop_info_polling(instance);

    } else if(state_code == STATE_CODE_UNSPECIFIED) {
        if(reason_code == REASON_CODE_UNSPECIFIED) {
            /* Nothing, occurs under normal operation */
        } else if(reason_code == REASON_CODE_NO_RESPONSE) {
            if(instance->state != WifiBackendStateReconnecting) {
                FURI_LOG_W(TAG, "No response from AP while connected/disconnected");
            }

        } else if(reason_code == REASON_CODE_ASSOC_DENIAL) {
            if(wifi_start_reconnecting(instance)) {
                wifi_stop_info_polling(instance);
            }

            FURI_LOG_W(TAG, "Forcefully disconnected from AP");

        } else if(reason_code == REASON_CODE_AP_NOT_FOUND) {
            if(instance->state != WifiBackendStateReconnecting) {
                FURI_LOG_W(TAG, "AP not found while connected/disconnected");
            }

        } else {
            if(wifi_start_reconnecting(instance)) {
                wifi_stop_info_polling(instance);
            }

            wifi_log_unhandled_reason_code(state_code, reason_code);
        }

    } else {
        FURI_LOG_T(TAG, "Module state: 0x%hhX, reason: 0x%hhX", state_code, reason_code);
    }
}

static void wifi_sleep_requested_handler(Wifi* instance, const WifiSleepRequestedEvent* event) {
    if(instance->state != WifiBackendStateDisconnected) {
        wifi_disconnect(instance);
    }

    instance->is_sleep_requested = true;
    api_lock_unlock(event->request_ack);
}

static void wifi_log_dropped_event(const WifiEvent* event) {
    if(event->type == WifiEventTypeModuleStats) {
        FURI_LOG_D(
            TAG,
            "Sleep requested, dropping module state: 0x%hhX, reason: 0x%hhX",
            event->module_stats.state_code,
            event->module_stats.reason_code);
    } else {
        FURI_LOG_D(TAG, "Sleep requested, dropping event %d", event->type);
    }
}

static void wifi_event_queue_callback(FuriEventLoopObject* object, void* context) {
    furi_assert(context);

    Wifi* instance = context;
    furi_assert(object == instance->event_queue);

    WifiEvent event;
    while(furi_message_queue_get(instance->event_queue, &event, 0) == FuriStatusOk) {
        const WifiEventType event_type = event.type;

        if(event_type == WifiEventTypeSleepRequested) {
            wifi_sleep_requested_handler(instance, &event.sleep_requested);
        } else if(instance->is_sleep_requested) {
            wifi_log_dropped_event(&event);
        } else if(event_type == WifiEventTypeScanFinished) {
            wifi_scan_finished_event_handler(instance, &event.scan_finished);
        } else if(event_type == WifiEventTypeModuleStats) {
            wifi_module_stats_event_handler(instance, &event.module_stats);
        } else {
            furi_crash("Invalid WifiEventType");
        }
    }
}

static void wifi_request_queue_callback(FuriEventLoopObject* object, void* context) {
    furi_assert(context);

    Wifi* instance = context;
    furi_assert(object == instance->request_queue);

    WifiRequest request;
    furi_check(furi_message_queue_get(instance->request_queue, &request, 0) == FuriStatusOk);

    const WifiRequestType request_type = request.type;
    furi_check(request_type < WifiRequestTypeBackendInfo);

    WifiResponse response = {0};
    sl_status_t status = SL_STATUS_NOT_INITIALIZED;

    if(instance->is_sleep_requested) {
        FURI_LOG_W(TAG, "NWP stopped, rejecting request %d", request_type);
    } else {
        status = wifi_request_handlers[request_type](instance, &request, &response);
    }

    if(status != SL_STATUS_IN_PROGRESS) {
        response.type = request_type;
        response.status = wifi_decode_sl_status(status);

        wifi_send_response(instance, &response);
    }
}

static bool wifi_send_event(Wifi* instance, const WifiEvent* event) {
    bool success;

    const FuriStatus status = furi_message_queue_put(
        instance->event_queue, event, furi_ms_to_ticks(EVENT_QUEUE_TIMEOUT_MS));

    if(status == FuriStatusOk) {
        success = true;
    } else {
        furi_check(status == FuriStatusErrorTimeout);
        success = false;
    }

    return success;
}

static sl_status_t wifi_scan_callback(
    sl_wifi_event_t event,
    sl_status_t status_code,
    sl_wifi_scan_result_t* data,
    uint32_t data_length,
    void* context) {
    furi_assert(context);
    Wifi* instance = context;

    const bool is_error = (status_code != SL_STATUS_OK);
    const bool is_done = (event == SL_WIFI_SCAN_RESULT_EVENT) && (data == NULL);

    if(is_error || is_done) {
        if(is_done && (data_length > SCAN_MAX_RESULTS_SIZE)) {
            FURI_LOG_W(TAG, "Too many scan results, some entries are discarded");
        }

        const WifiEvent wifi_event = {
            .type = WifiEventTypeScanFinished,
            .scan_finished =
                {
                    .status = status_code,
                },
        };

        if(!wifi_send_event(instance, &wifi_event)) {
            FURI_LOG_E(TAG, "BUG: %s failed to deliver event", __FUNCTION__);
        }
    }

    return status_code;
}

static sl_status_t wifi_stats_callback(
    sl_wifi_event_t event,
    sl_status_t status_code,
    void* data,
    uint32_t data_length,
    void* context) {
    furi_assert(context);
    Wifi* instance = context;

    if(event == SL_WIFI_STATS_MODULE_STATE_EVENT) {
        furi_assert(data);
        furi_assert(data_length == sizeof(sl_wifi_module_state_stats_response_t));

        const sl_wifi_module_state_stats_response_t* response = data;

        const WifiEvent wifi_event = {
            .type = WifiEventTypeModuleStats,
            .module_stats =
                {
                    .state_code = response->state_code,
                    .reason_code = response->reason_code,
                },
        };

        if(!wifi_send_event(instance, &wifi_event)) {
            FURI_LOG_E(TAG, "BUG: %s failed to deliver event", __FUNCTION__);
        }
    }

    return status_code;
}

static sl_status_t wifi_init_driver(Wifi* instance) {
    sl_status_t status;

    do {
        static const sl_wifi_advanced_client_configuration_t adv_cfg = {
            .max_retry_attempts =
                UINT32_MAX, // Try reconnecting indefinitely if connection was lost
            .scan_interval = SCAN_INTERVAL_S,
            .beacon_missed_count = BEACON_MISSED_COUNT,
            .first_time_retry_enable = 0, // Initial retry count handled separately
        };
        status =
            sl_wifi_set_advanced_client_configuration(SL_WIFI_CLIENT_2_4GHZ_INTERFACE, &adv_cfg);

        if(status != SL_STATUS_OK) {
            break;
        }

        status = sl_wifi_set_scan_callback_v2(wifi_scan_callback, instance);

        if(status != SL_STATUS_OK) {
            break;
        }

        status = sl_wifi_set_stats_callback_v2(wifi_stats_callback, instance);

        if(status != SL_STATUS_OK) {
            break;
        }

        sl_mac_address_t mac_addr;
        status = sl_wifi_get_mac_address(SL_WIFI_CLIENT_2_4GHZ_INTERFACE, &mac_addr);

        if(status != SL_STATUS_OK) {
            break;
        }

        wifi_net_tcpip_init(instance, &mac_addr);

    } while(false);

    return status;
}

static void wifi_power_state_callback(const void* item, void* context) {
    furi_assert(context);
    Wifi* instance = context;

    const PowerState* power_state = item;
    if(*power_state == PowerStateGoingToSleep) {
        const WifiEvent event = {
            .type = WifiEventTypeSleepRequested,
            .sleep_requested =
                {
                    .request_ack = api_lock_alloc_locked(),
                },
        };

        furi_check(
            furi_message_queue_put(instance->event_queue, &event, FuriWaitForever) ==
            FuriStatusOk);

        api_lock_wait_unlock_and_free(event.sleep_requested.request_ack);
    }
}

static void wifi_init_power(Wifi* instance) {
    Power* power = furi_record_open(RECORD_POWER);

    PowerState power_state;
    furi_state_get_subscribe(
        power_get_nwp_state(power), &power_state, wifi_power_state_callback, instance);

    instance->is_sleep_requested = (power_state == PowerStateGoingToSleep);
}

static Wifi* wifi_alloc(void) {
    Wifi* instance = malloc(sizeof(Wifi));

    instance->event_loop = furi_event_loop_alloc();
    instance->event_queue = furi_message_queue_alloc(EVENT_QUEUE_SIZE, sizeof(WifiEvent));
    instance->request_queue = furi_message_queue_alloc(REQUEST_QUEUE_SIZE, sizeof(WifiRequest));
    instance->event_pubsub = furi_pubsub_alloc();
    instance->info_timer = furi_event_loop_timer_alloc(
        instance->event_loop, wifi_backend_info_callback, FuriEventLoopTimerTypePeriodic, instance);
    instance->tcpip_lock = furi_semaphore_alloc(1, 0);
    instance->ipv6_ready_semaphore = furi_semaphore_alloc(1, 0);

    furi_record_open(RECORD_NETWORK);

    furi_event_loop_subscribe_message_queue(
        instance->event_loop,
        instance->event_queue,
        FuriEventLoopEventIn,
        wifi_event_queue_callback,
        instance);

    furi_event_loop_subscribe_message_queue(
        instance->event_loop,
        instance->request_queue,
        FuriEventLoopEventIn,
        wifi_request_queue_callback,
        instance);

    Intercom* intercom = furi_record_open(RECORD_INTERCOM);
    instance->intercom_ch_control = intercom_channel_open(
        intercom, IntercomChannelIdWifiControl, wifi_intercom_rx_callback, instance);
    instance->intercom_ch_data = intercom_channel_open(
        intercom, IntercomChannelIdWifiData, wifi_net_intercom_rx_callback, instance);

    wifi_init_power(instance);

    if(instance->is_sleep_requested) {
        FURI_LOG_W(TAG, "Sleep requested, not initialising");
    } else {
        const sl_status_t status = wifi_init_driver(instance);

        if(status != SL_STATUS_OK) {
            FURI_LOG_E(TAG, "Failed to initialise Wifi: %lX", status);
        }
    }

    furi_record_create(RECORD_WIFI, instance->event_pubsub);

    return instance;
}

int32_t wifi_srv(void* arg) {
    UNUSED(arg);

    Wifi* instance = wifi_alloc();
    furi_event_loop_run(instance->event_loop);

    return 0;
}

static const WifiRequestHandler wifi_request_handlers[WifiRequestTypeMax] = {
    [WifiRequestTypeInit] = wifi_init_request_handler,
    [WifiRequestTypeScan] = wifi_scan_request_handler,
    [WifiRequestTypeConnect] = wifi_connect_request_handler,
    [WifiRequestTypeDisconnect] = wifi_disconnect_request_handler,
};
