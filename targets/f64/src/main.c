#include <furi.h>
#include <flipper.h>
#include <furi_hal.h>
#include <furi_hal_power.h>
#include <furi_hal_resources.h>

#define TAG "Main"

/* Must fit the NWP initialisation, same as the Power service */
#define INIT_STACK_SIZE (4 * 1024)

/* No services are running at this point: the NWP is idle and the U5 wakeup line is untouched.
 * On failure or if the mode switch has been moved, boot normally, which also wakes up the U5. */
static FURI_NORETURN void init_enter_deep_sleep(void) {
    FURI_LOG_I(TAG, "Deep sleep requested before reset");

    if(furi_hal_power_init_nwp_for_deep_sleep()) {
        furi_hal_power_sleep_wakeup_clear();
        furi_hal_power_sleep_wakeup_gpio(&gpio_sw_off, GpioConditionRise);

        const bool is_mode_switch_moved = furi_hal_gpio_read(&gpio_sw_off);

        if(!is_mode_switch_moved) {
            FURI_LOG_I(TAG, "Going to deep sleep with wakeup on mode switch");
            furi_hal_power_deep_sleep();
        }

        FURI_LOG_I(TAG, "Mode switch left OFF position, resetting instead");
    }

    furi_hal_power_reset();
    furi_crash("failed to reset");
}

static int32_t init_task(void* context) {
    UNUSED(context);

    furi_hal_init();

    if(furi_hal_power_take_deep_sleep_request()) {
        init_enter_deep_sleep();
    }

    flipper_init();

    furi_background();
    return 0;
}

int main(void) {
    furi_init();

    furi_log_set_level(FuriLogLevelDebug);

    furi_hal_init_early();

    FuriThread* main_thread = furi_thread_alloc_ex("Init", INIT_STACK_SIZE, init_task, NULL);
    furi_thread_start(main_thread);

    furi_run();

    furi_crash("Kernel is Dead");
}

void abort(void) {
    furi_crash("AbortHandler");
}
