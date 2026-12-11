#pragma once

#include "wifi_common_i.h"

#include <lwip/netif.h>

#include <sl_ieee802_types.h>

#include <furi.h>
#include <intercom/intercom.h>
#include <network/network.h>
#include <power/power_service_917/power.h>

#include <toolbox/api_lock.h>

#define TAG "Wifi"

typedef enum {
    WifiEventTypeScanFinished,
    WifiEventTypeModuleStats,
    WifiEventTypeSleepRequested,
    WifiEventTypeMax,
} WifiEventType;

typedef struct {
    sl_status_t status;
} WifiScanFinishedEvent;

typedef struct {
    uint8_t state_code;
    uint8_t reason_code;
} WifiModuleStatsEvent;

typedef struct {
    FuriApiLock request_ack;
} WifiSleepRequestedEvent;

typedef struct {
    WifiEventType type;
    union {
        WifiScanFinishedEvent scan_finished;
        WifiModuleStatsEvent module_stats;
        WifiSleepRequestedEvent sleep_requested;
    };
} WifiEvent;

struct Wifi {
    FuriEventLoop* event_loop;
    FuriMessageQueue* event_queue;
    FuriMessageQueue* request_queue;
    FuriEventLoopTimer* info_timer;
    FuriPubSub* event_pubsub;
    IntercomChannel* intercom_ch_control;
    IntercomChannel* intercom_ch_data;
    FuriSemaphore* tcpip_lock;
    FuriSemaphore* ipv6_ready_semaphore;
    struct netif netif;
    uint32_t tx_drop_count;
    uint32_t rx_drop_count;
    WifiBackendState state;
    bool is_scan_in_progress;
    bool is_sleep_requested;
};

void wifi_net_tcpip_init(Wifi* instance, sl_mac_address_t* mac_addr);

void wifi_net_tcpip_netif_up(Wifi* instance);

void wifi_net_tcpip_netif_down(Wifi* instance);
