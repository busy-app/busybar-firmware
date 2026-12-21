#include "supervisor_backend_i.h"

#include <furi.h>

#include <cmsis_os2.h>
#include <sl_core.h>
#include <rsi_m4.h>
#include <sl_rsi_utility.h>
#include <sl_si91x_constants.h>
#include <sli_buffer_manager.h>
#include <sli_queue_manager.h>
#include <sli_command_engine.h>
#include <sli_wifi_command_engine_config.h>
#include <sli_hal_si91x.h>

// Mirrors TA_PKT_TX_DONE, private to WiseConnect's rsi_hal_mcu_m4_rom.c. The HAL thread waits for it
// after every frame it hands to the NWP, so a flag that stays set points to a lost wake-up.
#define SUPERVISOR_NWP_TA_PKT_TX_DONE_FLAG (1UL << 1)

// The U5 receives these logs over a 230400 baud UART into a 256 byte buffer, which a burst of
// diagnostic lines overruns unless each line has time to drain
#define SUPERVISOR_NWP_DIAGNOSTICS_LINE_DELAY_MS (50)

// Defined in WiseConnect's rsi_hal_mcu_m4_rom.c, which has no public declaration for it
extern osEventFlagsId_t ta_events;

typedef void (*SupervisorNwpDiagnosticsSection)(void);

static const char* const supervisor_nwp_command_type_names[] = {
    [SLI_WIFI_COMMAND_ENGINE_COMMON_COMMAND_PACKET] = "Common",
    [SLI_WIFI_COMMAND_ENGINE_WIFI_COMMAND_PACKET] = "Wlan",
    [SLI_WIFI_COMMAND_ENGINE_NETWORK_COMMAND_PACKET] = "Network",
    [SLI_WIFI_COMMAND_ENGINE_BLE_COMMAND_PACKET] = "Ble",
    [SLI_WIFI_COMMAND_ENGINE_SOCKET_COMMAND_PACKET] = "Socket",
};

static_assert(
    COUNT_OF(supervisor_nwp_command_type_names) == SLI_WIFI_COMMAND_ENGINE_MAX_PACKET_TYPES);

static const char* const supervisor_nwp_pool_names[] = {
    [SLI_BUFFER_MANAGER_CE_TX_POOL] = "CeTx",
    [SLI_BUFFER_MANAGER_CE_RX_POOL] = "CeRx",
    [SLI_BUFFER_MANAGER_CE_DATA_POOL] = "CeData",
    [SLI_BUFFER_MANAGER_CE_METADATA_POOL] = "CeMeta",
    [SLI_BUFFER_MANAGER_HAL_METADATA_POOL] = "HalMeta",
    [SLI_BUFFER_MANAGER_CP_CMD_TX_POOL] = "CpCmdTx",
    [SLI_BUFFER_MANAGER_CP_CMD_RX_POOL] = "CpCmdRx",
    [SLI_BUFFER_MANAGER_CP_DATA_TX_POOL] = "CpDataTx",
    [SLI_BUFFER_MANAGER_CP_DATA_RX_POOL] = "CpDataRx",
    [SLI_BUFFER_MANAGER_QUEUE_NODE_POOL] = "QueueNode",
};

static_assert(COUNT_OF(supervisor_nwp_pool_names) == SLI_BUFFER_MANAGER_MAX_POOL);

// Threads on the path to the NWP, named by WiseConnect, FreeRTOS, LwIP and our services
static const char* const supervisor_nwp_thread_names[] = {
    "hal_si91x",
    "Wi-Fi Command Engine",
    "event engine",
    "TimersSrv",
    "LwipWorker",
    "WifiSrv",
    "IntercomSrv",
    "MatterSrv",
};

static void supervisor_nwp_diagnostics_log_registers(void) {
    uint16_t interrupt_status = 0;
    sli_si91x_bus_read_interrupt_status(&interrupt_status);

    const uint32_t p2p_status = P2P_STATUS_REG;
    const bool is_tx_done_pending =
        (ta_events != NULL) && (osEventFlagsGet(ta_events) & SUPERVISOR_NWP_TA_PKT_TX_DONE_FLAG);

    FURI_LOG_W(
        TAG,
        "NWP: int_status=0x%02X buffer_full=%u rx_pending=%u p2p_status=0x%08lX ta_active=%u wakeup_req=%u tx_done_pending=%u",
        interrupt_status,
        (interrupt_status & SLI_WIFI_BUFFER_FULL) != 0,
        (interrupt_status & SLI_RX_PKT_PENDING) != 0,
        p2p_status,
        (p2p_status & TA_is_active) != 0,
        (p2p_status & M4_wakeup_TA) != 0,
        is_tx_done_pending);
}

static void supervisor_nwp_diagnostics_log_interrupts(void) {
    const uint32_t nwp_intr_status = TASS_P2P_INTR_CLEAR;
    const uint32_t nwp_intr_mask = TASS_P2P_INTR_MASK_SET;
    const uint32_t m4_intr_status = M4SS_P2P_INTR_SET_REG;

    FURI_LOG_W(
        TAG,
        "P2P: nwp_intr=0x%08lX tx_done=%u rx_done=%u nwp_mask=0x%08lX m4_intr=0x%08lX tx_pending=%u rx_buffer_valid=%u irq_enabled=%lu irq_pending=%lu irq_prio=%lu",
        nwp_intr_status,
        (nwp_intr_status & TX_PKT_TRANSFER_DONE_INTERRUPT) != 0,
        (nwp_intr_status & RX_PKT_TRANSFER_DONE_INTERRUPT) != 0,
        nwp_intr_mask,
        m4_intr_status,
        (m4_intr_status & TX_PKT_PENDING_INTERRUPT) != 0,
        (m4_intr_status & RX_BUFFER_VALID) != 0,
        NVIC_GetEnableIRQ(TASS_P2P_IRQn),
        NVIC_GetPendingIRQ(TASS_P2P_IRQn),
        NVIC_GetPriority(TASS_P2P_IRQn));
}

static uint32_t supervisor_nwp_diagnostics_get_wait_ticks(
    const sli_si91x_m4_interface_diagnostics_t* diagnostics) {
    uint32_t wait_ticks = 0;

    if(diagnostics->is_waiting_for_tx_done) {
        wait_ticks = furi_get_tick() - diagnostics->tx_done_wait_start_tick;
    }

    return wait_ticks;
}

static void supervisor_nwp_diagnostics_log_m4_interface(void) {
    sli_si91x_m4_interface_diagnostics_t diagnostics;
    sli_si91x_get_m4_interface_diagnostics(&diagnostics);

    const uint32_t wait_ticks = supervisor_nwp_diagnostics_get_wait_ticks(&diagnostics);

    FURI_LOG_W(
        TAG,
        "M4IF: tx_raised=%lu tx_done_isr=%lu rx_done_isr=%lu buf_clear_isr=%lu other_isr=%lu invalid_isr=%lu set_fail=%lu stale=%lu timeouts=%lu late=%lu polled=%lu lost=%lu waiting=%u/%luticks",
        diagnostics.tx_pending_raised_count,
        diagnostics.tx_done_isr_count,
        diagnostics.rx_done_isr_count,
        diagnostics.buffer_full_clear_isr_count,
        diagnostics.other_isr_count,
        diagnostics.invalid_isr_count,
        diagnostics.tx_done_set_failure_count,
        diagnostics.stale_tx_done_count,
        diagnostics.tx_done_timeout_count,
        diagnostics.tx_done_late_count,
        diagnostics.tx_done_polled_count,
        diagnostics.tx_done_lost_count,
        diagnostics.is_waiting_for_tx_done,
        wait_ticks);
    furi_delay_ms(SUPERVISOR_NWP_DIAGNOSTICS_LINE_DELAY_MS);

    FURI_LOG_W(
        TAG,
        "M4IF reraise: done_with_pending=%lu reraised=%lu taken=%lu done_after_reraise=%lu",
        diagnostics.tx_done_with_pending_count,
        diagnostics.tx_pending_reraise_count,
        diagnostics.tx_pending_taken_count,
        diagnostics.tx_done_after_reraise_count);

    if(diagnostics.tx_done_timeout_count > 0) {
        furi_delay_ms(SUPERVISOR_NWP_DIAGNOSTICS_LINE_DELAY_MS);
        FURI_LOG_W(
            TAG,
            "M4IF last timeout: nwp_intr=0x%08lX m4_intr=0x%08lX p2p_status=0x%08lX",
            diagnostics.last_timeout_tass_intr_status,
            diagnostics.last_timeout_m4_intr_set,
            diagnostics.last_timeout_p2p_status);
    }
}

static void supervisor_nwp_diagnostics_log_hal(void) {
    sli_hal_si91x_diagnostics_t diagnostics;
    const sl_status_t status = sli_hal_si91x_get_diagnostics(&diagnostics);

    if(status == SL_STATUS_OK) {
        FURI_LOG_W(
            TAG,
            "HAL: wifi_tx=%lu ble_tx=%lu rx=%lu events=0x%08lX global_frame_pending=%u tx_in_progress=%u frame=0x%04X len=%u queue=%u",
            diagnostics.wifi_tx_queue_count,
            diagnostics.ble_tx_queue_count,
            diagnostics.rx_queue_count,
            diagnostics.pending_events,
            diagnostics.is_global_frame_pending,
            diagnostics.is_tx_in_progress,
            diagnostics.tx_frame_type,
            diagnostics.tx_length,
            diagnostics.tx_queue_id);
    } else {
        FURI_LOG_W(TAG, "HAL: failed to get diagnostics: 0x%lX", status);
    }
}

static void supervisor_nwp_diagnostics_cat_queue_head(
    FuriString* line,
    const char* label,
    const sli_queue_t* queue,
    uint32_t now_ticks) {
    bool is_present = false;
    uint16_t frame_id = 0;
    uint8_t tx_status = 0;
    uint32_t age_ticks = 0;

    // The command engine guards its queues and their metadata with the CORE atomic section
    const CORE_irqState_t state = CORE_EnterAtomic();
    const sli_queue_node_t* node = queue->head;

    if((node != NULL) && (node->data != NULL)) {
        const sli_command_engine_metadata_t* metadata = node->data;
        frame_id = metadata->tx_info.frame_id;
        tx_status = metadata->tx_status;
        age_ticks = now_ticks - metadata->packet_start_tickcount;
        is_present = true;
    }

    CORE_ExitAtomic(state);

    if(is_present) {
        furi_string_cat_printf(
            line, " %s=0x%04X/tx%u/%luticks", label, frame_id, tx_status, age_ticks);
    } else {
        furi_string_cat_printf(line, " %s=none", label);
    }
}

static void supervisor_nwp_diagnostics_log_command_type(
    sli_wifi_command_engine_packet_types_t packet_type,
    uint32_t now_ticks) {
    const char* name = supervisor_nwp_command_type_names[packet_type];
    sli_command_engine_queue_info_t* queue_info = NULL;
    sli_command_engine_packet_type_configuration_t* configuration = NULL;

    const sl_status_t status = sli_command_engine_get_dynamic_packet_info(
        &sli_wifi_command_engine, packet_type, &queue_info, &configuration);

    if(status == SL_STATUS_OK) {
        uint32_t queued_count = 0;
        sli_queue_manager_get_node_count(&queue_info->packet_queue, &queued_count);

        FuriString* line = furi_string_alloc_printf(
            "CE %s: in_flight=%u/%u queued=%lu",
            name,
            queue_info->in_flight_command_count,
            configuration->max_in_flight_command_count,
            queued_count);

        supervisor_nwp_diagnostics_cat_queue_head(
            line, "oldest_in_flight", &queue_info->inflight_packet_queue, now_ticks);
        supervisor_nwp_diagnostics_cat_queue_head(
            line, "oldest_queued", &queue_info->packet_queue, now_ticks);

        FURI_LOG_W(TAG, "%s", furi_string_get_cstr(line));
        furi_string_free(line);
    } else {
        FURI_LOG_W(TAG, "CE %s: failed to get packet info: 0x%lX", name, status);
    }
}

static void supervisor_nwp_diagnostics_log_command_engine(void) {
    const uint32_t now_ticks = furi_get_tick();

    for(size_t i = 0; i < SLI_WIFI_COMMAND_ENGINE_MAX_PACKET_TYPES; ++i) {
        supervisor_nwp_diagnostics_log_command_type(i, now_ticks);
        furi_delay_ms(SUPERVISOR_NWP_DIAGNOSTICS_LINE_DELAY_MS);
    }
}

static void supervisor_nwp_diagnostics_log_pools(void) {
    FuriString* line = furi_string_alloc_set_str("Pools:");

    for(size_t i = 0; i < SLI_BUFFER_MANAGER_MAX_POOL; ++i) {
        sli_buffer_manager_pool_usage_t usage;

        if(sli_buffer_manager_get_pool_usage(i, &usage) == SL_STATUS_OK) {
            furi_string_cat_printf(
                line,
                " %s=%u/%u",
                supervisor_nwp_pool_names[i],
                usage.allocated_count,
                usage.max_count);
        }
    }

    sli_buffer_manager_pool_usage_t common_usage;

    if(sli_buffer_manager_get_common_pool_usage(&common_usage) == SL_STATUS_OK) {
        furi_string_cat_printf(
            line,
            " Common=%u/%u(%u pools)",
            common_usage.allocated_count,
            common_usage.max_count,
            common_usage.pool_count);
    }

    FURI_LOG_W(TAG, "%s", furi_string_get_cstr(line));
    furi_string_free(line);
}

static bool supervisor_nwp_diagnostics_is_watched_thread(const char* name) {
    bool is_watched = false;

    for(size_t i = 0; i < COUNT_OF(supervisor_nwp_thread_names); ++i) {
        if(strcmp(name, supervisor_nwp_thread_names[i]) == 0) {
            is_watched = true;
            break;
        }
    }

    return is_watched;
}

static void supervisor_nwp_diagnostics_log_threads(void) {
    FuriThreadList* thread_list = furi_thread_list_alloc();
    FuriString* line = furi_string_alloc_set_str("Threads:");

    if(furi_thread_enumerate(thread_list)) {
        for(size_t i = 0; i < furi_thread_list_size(thread_list); ++i) {
            const FuriThreadListItem* item = furi_thread_list_get_at(thread_list, i);

            if(supervisor_nwp_diagnostics_is_watched_thread(item->name)) {
                furi_string_cat_printf(
                    line,
                    " %s=%s/p%u/free%lu",
                    item->name,
                    item->state,
                    (unsigned)item->priority,
                    item->stack_min_free);
            }
        }
    } else {
        furi_string_cat_str(line, " failed to enumerate");
    }

    FURI_LOG_W(TAG, "%s", furi_string_get_cstr(line));
    furi_string_free(line);
    furi_thread_list_free(thread_list);
}

static const SupervisorNwpDiagnosticsSection supervisor_nwp_diagnostics_sections[] = {
    supervisor_nwp_diagnostics_log_registers,
    supervisor_nwp_diagnostics_log_interrupts,
    supervisor_nwp_diagnostics_log_m4_interface,
    supervisor_nwp_diagnostics_log_hal,
    supervisor_nwp_diagnostics_log_command_engine,
    supervisor_nwp_diagnostics_log_pools,
    supervisor_nwp_diagnostics_log_threads,
};

void supervisor_nwp_diagnostics_log(void) {
    for(size_t i = 0; i < COUNT_OF(supervisor_nwp_diagnostics_sections); ++i) {
        supervisor_nwp_diagnostics_sections[i]();
        furi_delay_ms(SUPERVISOR_NWP_DIAGNOSTICS_LINE_DELAY_MS);
    }
}

uint32_t supervisor_nwp_diagnostics_get_tx_done_wait_ticks(void) {
    sli_si91x_m4_interface_diagnostics_t diagnostics;
    sli_si91x_get_m4_interface_diagnostics(&diagnostics);

    return supervisor_nwp_diagnostics_get_wait_ticks(&diagnostics);
}
