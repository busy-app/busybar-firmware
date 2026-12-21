#pragma once

#include <stdint.h>

#define TAG "Supervisor"

// NWP diagnostics

void supervisor_nwp_diagnostics_log(void);

// Ticks the frame being handed to the NWP has waited for TX done so far, 0 if there is none
uint32_t supervisor_nwp_diagnostics_get_tx_done_wait_ticks(void);
