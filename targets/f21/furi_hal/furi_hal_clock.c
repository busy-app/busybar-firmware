#include <core/log.h>
#include <core/check.h>
#include <furi_hal_bus.h>
#include <furi_hal_gpio.h>
#include <furi_hal_resources.h>
#include <furi_hal_clock.h>

#include <stm32u5xx_ll_cortex.h>
#include <stm32u5xx_ll_system.h>
#include <stm32u5xx_ll_pwr.h>
#include <stm32u5xx_ll_utils.h>

#define TAG "FuriHalClock"

#define CPU_CLOCK_EARLY_HZ 4000000U
#define TICK_INT_PRIORITY  15U

// Common PLL1 settings
#define FURI_CLOCK_PLL1_M 1
#define FURI_CLOCK_PLL1_N 10
// PLL1R is used for system clock
#define FURI_CLOCK_PLL1_R 1
// PLL1P is used for SDMMC12 block
#define FURI_CLOCK_PLL1_P 1

// PLL2P is used for SAI1 block: 22.579 MHz, a multiple of the 44100 Hz sample rate
#define FURI_CLOCK_PLL2_M           1
#define FURI_CLOCK_PLL2_N           21
#define FURI_CLOCK_PLL2_FRACN       1376
#define FURI_CLOCK_PLL2_FRACN_SCALE 8192
#define FURI_CLOCK_PLL2_P           15

void furi_hal_clock_init_early(void) {
    LL_SetSystemCoreClock(CPU_CLOCK_EARLY_HZ);
    LL_InitTick(SystemCoreClock, 1000U);
}

void furi_hal_clock_deinit_early(void) {
}

static void furi_hal_clock_init_pll2(void) {
    LL_RCC_PLL2_ConfigDomain_SAI(
        LL_RCC_PLL2SOURCE_HSE, FURI_CLOCK_PLL2_M, FURI_CLOCK_PLL2_N, FURI_CLOCK_PLL2_P);
    LL_RCC_PLL2_SetVCOInputRange(LL_RCC_PLLINPUTRANGE_8_16);

    LL_RCC_PLL2FRACN_Disable();
    LL_RCC_PLL2_SetFRACN(FURI_CLOCK_PLL2_FRACN);
    LL_RCC_PLL2FRACN_Enable();

    LL_RCC_PLL2_EnableDomain_SAI();
    LL_RCC_PLL2_Enable();

    while(LL_RCC_PLL2_IsReady() != 1) {
    }
}

static uint32_t furi_hal_clock_get_pll2p_freq(void) {
    const uint32_t multiplier =
        FURI_CLOCK_PLL2_N * FURI_CLOCK_PLL2_FRACN_SCALE + FURI_CLOCK_PLL2_FRACN;
    const uint64_t vco_freq =
        (uint64_t)(HSE_VALUE / FURI_CLOCK_PLL2_M) * multiplier / FURI_CLOCK_PLL2_FRACN_SCALE;

    return vco_freq / FURI_CLOCK_PLL2_P;
}

void furi_hal_clock_init(void) {
    // TODO: here lies the dragon
    // We need to figure out how to properly initialize the clocks

    LL_SYSTICK_DisableIT();
    // furi_hal_bus_enable(FuriHalBusPWR); // moved to nvm early init
    furi_hal_bus_enable(FuriHalBusSYSCFG);

    // Todo move to furi_hal_bus? furi_hal_cortex?
    LL_PWR_EnableVddIO2();

    LL_FLASH_SetLatency(LL_FLASH_LATENCY_4);
    while(LL_FLASH_GetLatency() != LL_FLASH_LATENCY_4) {
    }

    LL_PWR_SetRegulVoltageScaling(LL_PWR_REGU_VOLTAGE_SCALE1);
    while(LL_PWR_IsActiveFlag_VOS() == 0) {
    }

    LL_RCC_HSE_Enable();
    while(LL_RCC_HSE_IsReady() != 1) {
    }

    LL_RCC_LSE_SetDriveCapability(LL_RCC_LSEDRIVE_LOW);
    LL_RCC_LSE_EnablePropagation();
    LL_RCC_LSE_Enable();

    while(LL_RCC_LSE_IsReady() != 1) {
    }

#ifdef FURI_HAL_CLOCK_MCO
    furi_hal_gpio_init_ex(
        &gpio_i2s_sck, GpioModeAltFunctionPushPull, GpioPullNo, GpioSpeedHigh, GpioAltFn0MCO);
    LL_RCC_ConfigMCO(FURI_HAL_CLOCK_MCO, LL_RCC_MCO1_DIV_1);
#endif

    // PLL1R used for system clock, 160 MHz
    LL_RCC_PLL1_ConfigDomain_SYS(
        LL_RCC_PLL1SOURCE_HSE, FURI_CLOCK_PLL1_M, FURI_CLOCK_PLL1_N, FURI_CLOCK_PLL1_R);

    // PLL1P used for SDMMC block
    // ST has very weird naming conventions for the PLLs
    LL_RCC_PLL1_ConfigDomain_SAI(
        LL_RCC_PLL1SOURCE_HSE, FURI_CLOCK_PLL1_M, FURI_CLOCK_PLL1_N, FURI_CLOCK_PLL1_P);

    LL_RCC_PLL1_EnableDomain_SYS();
    LL_RCC_PLL1_EnableDomain_SAI();
    LL_RCC_SetPll1EPodPrescaler(LL_RCC_PLL1MBOOST_DIV_1);
    LL_RCC_PLL1_SetVCOInputRange(LL_RCC_PLLINPUTRANGE_8_16);
    LL_RCC_PLL1_Enable();

    while(LL_RCC_PLL1_IsReady() != 1) {
    }

    furi_hal_clock_init_pll2();

    /* Intermediate AHB prescaler 2 when target frequency clock is higher than 80 MHz */
    LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_2);

    LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_PLL1);
    while(LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_PLL1) {
    }

    /* Insure 1us transition state at intermediate medium speed clock*/
    for(__IO uint32_t i = (160 >> 1); i != 0; i--)
        ;

    LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_1);
    LL_RCC_SetAPB1Prescaler(LL_RCC_APB1_DIV_1);
    LL_RCC_SetAPB2Prescaler(LL_RCC_APB2_DIV_1);
    LL_RCC_SetAPB3Prescaler(LL_RCC_APB3_DIV_1);

    LL_SetSystemCoreClock(160000000);
    LL_InitTick(SystemCoreClock, 1000U);
    LL_SYSTICK_EnableIT();

    LL_RCC_HSI_Enable();
    while(LL_RCC_HSI_IsReady() != 1) {
    }

    LL_RCC_MSI_EnableRangeSelection();
    LL_RCC_MSI_SetCalibTrimming(16, LL_RCC_MSI_OSCILLATOR_0);
    LL_RCC_MSIK_SetRange(LL_RCC_MSIKRANGE_15);
    LL_RCC_MSIK_Enable();
    while(LL_RCC_MSIK_IsReady() != 1) {
    }

    FURI_LOG_I(TAG, "Init OK");
}

uint32_t furi_hal_clock_get_freq(FuriHalClockHW hw) {
    switch(hw) {
    case FuriHalClockHwSdMmc12:
        furi_check(
            LL_RCC_GetSDMMCKernelClockSource(LL_RCC_SDMMC_KERNELCLKSOURCE) ==
            LL_RCC_SDMMC12_KERNELCLKSOURCE_PLL1);
        furi_check(LL_RCC_PLL1_GetMainSource() == LL_RCC_PLL1SOURCE_HSE);
        furi_check(LL_RCC_PLL1_GetDivider() == FURI_CLOCK_PLL1_M);
        furi_check(LL_RCC_PLL1_GetN() == FURI_CLOCK_PLL1_N);
        furi_check(LL_RCC_PLL1_GetP() == FURI_CLOCK_PLL1_P);
        return (HSE_VALUE / FURI_CLOCK_PLL1_M * FURI_CLOCK_PLL1_N / FURI_CLOCK_PLL1_P);
    case FuriHalClockHwSAI1:
        furi_check(LL_RCC_GetSAIClockSource(LL_RCC_SAI1_CLKSOURCE) == LL_RCC_SAI1_CLKSOURCE_PLL2);
        furi_check(LL_RCC_PLL2_GetSource() == LL_RCC_PLL2SOURCE_HSE);
        furi_check(LL_RCC_PLL2_GetDivider() == FURI_CLOCK_PLL2_M);
        furi_check(LL_RCC_PLL2_GetN() == FURI_CLOCK_PLL2_N);
        furi_check(LL_RCC_PLL2FRACN_IsEnabled());
        furi_check(LL_RCC_PLL2_GetFRACN() == FURI_CLOCK_PLL2_FRACN);
        furi_check(LL_RCC_PLL2_GetP() == FURI_CLOCK_PLL2_P);
        return furi_hal_clock_get_pll2p_freq();

    default:
        furi_crash("Unknown hardware");
        break;
    }

    return 0;
}
