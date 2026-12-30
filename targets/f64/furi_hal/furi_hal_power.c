#include "furi_hal_power.h"
#include "furi_hal_cortex.h"
#include "furi_hal_qspi_flash.h"

#include <wifi_config.h>

#include <sl_wifi.h>
#include <sl_wifi_callback_framework.h>
#include <sli_wifi_power_profile.h>
#include <sli_hal_si91x.h>
#include <si91x_device.h>
#include <rsi_wisemcu_hardware_setup.h>
#include <rsi_rom_power_save.h>
#include <rsi_rom_clks.h>
#include <sli_si91x_power_manager.h>
#include <sli_si91x_clock_manager.h>
#include <sl_si91x_hal_soc_soft_reset.h>

#define TAG "FuriHalPower"

/* Keys are fixed by silicon, see sl_si91x_secure_storage.c */
#define STORAGE_UNLOCK_KEY (0x91437B2BUL)
#define STORAGE_LOCK_KEY   (0xCCCCCCCCUL)

#define DEEP_SLEEP_REQUEST_MAGIC (0x50454C53UL)

/* These make the NWP signal on ULP GPIO 1, which is the U5 wakeup line */
#define NWP_WAKEUP_INDICATION_FEATURES \
    (SL_SI91X_FEAT_ULP_GPIO_BASED_HANDSHAKE | SL_SI91X_FEAT_DEV_TO_HOST_ULP_GPIO_1)

void furi_hal_power_reset(void) {
    furi_hal_cortex_system_reset();
}

/* Storage register 2 survives system reset. Registers 0 and 1 must not be used: they are
 * the same as M4_BBFF_STORAGE1 and 2, which belong to the bootloader and the SDK. */
static void furi_hal_power_write_deep_sleep_request(uint32_t value) {
    RSI_PS_NpssPeriPowerUp(SLPSS_PWRGATE_ULP_MCUSTORE2);
    MCU_SECURE_STORAGE->MCU_STORAGE_WRITE_KEY = STORAGE_UNLOCK_KEY;
    __DSB();
    MCU_SECURE_STORAGE->MCU_STORAGE_REG2 = value;
    __DSB();
    MCU_SECURE_STORAGE->MCU_STORAGE_WRITE_KEY = STORAGE_LOCK_KEY;
    __DSB();
}

void furi_hal_power_reset_to_deep_sleep(void) {
    furi_hal_power_write_deep_sleep_request(DEEP_SLEEP_REQUEST_MAGIC);
    furi_check(MCU_SECURE_STORAGE->MCU_STORAGE_REG2 == DEEP_SLEEP_REQUEST_MAGIC);

    /* Unlike a plain NVIC_SystemReset(), documented to reset the NWP as well */
    sl_si91x_soc_nvic_reset();
    furi_crash("failed to reset");
}

bool furi_hal_power_take_deep_sleep_request(void) {
    const bool is_requested = (MCU_SECURE_STORAGE->MCU_STORAGE_REG2 == DEEP_SLEEP_REQUEST_MAGIC);

    if(is_requested) {
        furi_hal_power_write_deep_sleep_request(0);
    }

    return is_requested;
}

bool furi_hal_power_init_nwp_for_deep_sleep(void) {
    sl_wifi_device_configuration_t config = wifi_config_client;
    config.boot_config.feature_bit_map &= ~NWP_WAKEUP_INDICATION_FEATURES;

    const sl_status_t status = sl_wifi_init(&config, NULL, sl_wifi_default_event_handler);
    const bool success = (status == SL_STATUS_OK);

    if(!success) {
        FURI_LOG_E(TAG, "Failed to initialise NWP: 0x%lX", status);
    }

    return success;
}

#define ALL_WAKEUP_SOURCES                                                                   \
    (WDT_INTR_BASED_WAKEUP | MSEC_BASED_WAKEUP | SEC_BASED_WAKEUP | ALARM_BASED_WAKEUP |     \
     SDCSS_BASED_WAKEUP | ULPSS_BASED_WAKEUP | SYSRTC_BASED_WAKEUP | COMPR_BASED_WAKEUP |    \
     GPIO_BASED_WAKEUP | M4_PROCS_BASED_WAKEUP | WIRELESS_BASED_WAKEUP | HOST_BASED_WAKEUP | \
     DST_BASED_WAKEUP | WIC_BASED_WAKEUP)
#define SL_SLEEP_STACK_USAGE_ADDRESS     0x1b000
#define SL_SLEEP_VECTOR_OFFSET           0x0
#define SL_SLEEP_WAKEUP_CALLBACK_ADDRESS 0x1e000

void furi_hal_power_sleep_wakeup_clear(void) {
    MCU_FSM->MCU_FSM_SLEEP_CTRLS_AND_WAKEUP_MODE &= ~ALL_WAKEUP_SOURCES;
}

static void furi_hal_power_dummy_interrupt_handler(void* context) {
    UNUSED(context);
}

void furi_hal_power_sleep_wakeup_gpio(const GpioPin* wakeup_pin, GpioCondition wakeup_condition) {
    furi_check(wakeup_pin);
    furi_check(wakeup_pin->type == GpioTypeUulp); // HP and ULP are disabled in PS0 (deep sleep)

    furi_hal_gpio_init_ex(
        wakeup_pin, GpioModeInput, GpioPullNo, GpioSpeedLow, GpioAltFn2UulpWakeup);
    furi_hal_gpio_add_int_callback(
        wakeup_pin, wakeup_condition, furi_hal_power_dummy_interrupt_handler, NULL);
    furi_hal_gpio_enable_int_callback(wakeup_pin);

    MCU_FSM->GPIO_WAKEUP_REGISTER |= 1 << wakeup_pin->pin;
    MCU_FSM->MCU_FSM_SLEEP_CTRLS_AND_WAKEUP_MODE_b.GPIO_BASED_WAKEUP_b = 1;
}

static void furi_hal_power_trigger_nwp_sleep(void) {
    sl_wifi_performance_profile_v2_t wifi_profile = {
        .profile = SL_WIFI_SYSTEM_DEEP_SLEEP_WITHOUT_RAM_RETENTION};
    sl_bt_performance_profile_t bt_profile = {
        .profile = SL_WIFI_SYSTEM_DEEP_SLEEP_WITHOUT_RAM_RETENTION};

    /* The M4 stalls on its way to sleep if the NWP falls asleep first */
    sli_hal_si91x_hold_nwp_awake_until_sleep();

    sl_status_t status = sli_wifi_send_power_save_request(&wifi_profile, &bt_profile);
    if(status != SL_STATUS_OK) {
        FURI_LOG_E("sleep", "err: 0x%lx", status);
        furi_crash("failed to put NWP to sleep");
    }
}

/**
 * @brief Equivalent to `trigger_sleep` in sli_si91x_power_manager.c, but one
 * that we can call directly
 */
static void furi_hal_power_trigger_m4_sleep(sli_power_sleep_config_t* config, uint8_t sleep_type) {
    sl_si91x_clock_manager_control_pll(SOC_PLL, ENABLE);
    RSI_PS_RetentionSleepConfig(
        config->stack_address,
        config->wakeup_callback_address,
        config->vector_offset,
        config->mode);
    sl_si91x_clock_manager_control_pll(SOC_PLL, DISABLE);
    sl_si91x_clock_manager_control_pll(INTF_PLL, DISABLE);
    sl_si91x_clock_manager_control_pll(I2S_PLL, DISABLE);
    rsi_error_t status = RSI_PS_EnterDeepSleep(sleep_type, config->low_freq_clock);
    if(status != SL_STATUS_OK) {
        FURI_LOG_E("sleep", "err: 0x%x", status);
        furi_crash("failed to put M4 to sleep");
    }
}

void furi_hal_power_deep_sleep(void) {
    furi_thread_set_current_priority(FuriThreadPriorityHighest);

    furi_hal_power_trigger_nwp_sleep();

    FURI_CRITICAL_ENTER();

    sli_si91x_power_manager_low_power_hw_config(true);
    sli_si91x_clock_manager_config_clks_on_ps_change(
        SL_SI91X_POWER_MANAGER_SLEEP, SL_SI91X_POWER_MANAGER_POWERSAVE);
    /* Without CLOCK_ROMDRIVER_PRESENT the clock manager leaves QSPI on INTF_PLL,
     * which is about to be turned off.
     * The switch must occur here: until the above call, ULPREF is clocked
     * by the 40 MHz XTAL, not the RC oscillator. */
    furi_check(furi_hal_qspi_flash_clk_config(M4CLK, QSPI_ULPREFCLK, 0, 0, 1) == RSI_OK);

    sli_power_sleep_config_t config = {
        .low_freq_clock = SLI_SI91X_POWER_MANAGER_DISABLE_LF_MODE,
        .mode = SLI_SI91X_POWER_MANAGER_WAKEUP_FROM_FLASH_MODE,
        .stack_address = SL_SLEEP_STACK_USAGE_ADDRESS,
        .vector_offset = SL_SLEEP_VECTOR_OFFSET,
        .wakeup_callback_address = SL_SLEEP_WAKEUP_CALLBACK_ADDRESS,
    };
    furi_hal_power_trigger_m4_sleep(&config, SLEEP_WITHOUT_RETENTION);

    furi_crash("failed to enter sleep");
    FURI_CRITICAL_EXIT();
}
