#include "low_power_i.h"

static void low_power_setting_flush(LowPower* instance) {
    furi_assert(instance);
    if(!instance->settings_dirty) {
        return;
    }
    if(!low_power_settings_save(&instance->settings)) {
        FURI_LOG_E(TAG, "Failed to save settings");
    } else {
        FURI_LOG_D(TAG, "Settings saved");
        instance->settings_dirty = false;
    }
}

static void low_power_enter_standby(LowPower* instance) {
    front_display_sleep_mode(instance->front_display, true);
    back_display_set_sleep_mode(instance->back_display, true);
    light_sensor_sleep(instance->light_sensor, true);
}

static void low_power_exit_standby(LowPower* instance) {
    FURI_LOG_D(TAG, "Exit");
    front_display_sleep_mode(instance->front_display, false);
    back_display_set_sleep_mode(instance->back_display, false);
    light_sensor_sleep(instance->light_sensor, false);
}

static void low_power_enter_sleep(LowPower* instance) {
    FURI_LOG_D(TAG, "Enter sleep");
    low_power_setting_flush(instance);
    power_deep_sleep(instance->power);
}

static void low_power_sleep_holdoff_timer_callback(void* context) {
    LowPower* instance = context;
    furi_assert(instance);
    low_power_enter_sleep(instance);
}

static void low_power_setting_save_timer_callback(void* context) {
    LowPower* instance = context;
    furi_assert(instance);
    low_power_setting_flush(instance);
}

static void low_power_update_sleep_timer(LowPower* instance) {
    FuriEventLoopTimer* const timer = instance->sleep_holdoff_timer;

    if(instance->is_sleep_locked ||
       (instance->settings.sleep.mode != LowPowerModeSleepAfterHoldoff)) {
        FURI_LOG_D(TAG, "Holdoff stop");
        furi_event_loop_timer_stop(timer);

    } else {
        const uint32_t holdoff_ticks = instance->settings.sleep.holdoff_duration;
        const uint32_t elapsed_ticks = furi_get_tick() - instance->holdoff_start_tick;
        const uint32_t remaining_ticks =
            (holdoff_ticks > elapsed_ticks) ? (holdoff_ticks - elapsed_ticks) : 0;

        FURI_LOG_D(TAG, "Holdoff: %lu of %lu ticks left", remaining_ticks, holdoff_ticks);
        furi_event_loop_timer_start(timer, remaining_ticks);
    }
}

static void low_power_update_sleep_lock(LowPower* instance) {
    const bool is_sleep_locked = (instance->lock_count > 0) || instance->is_usb_connected;

    if(is_sleep_locked != instance->is_sleep_locked) {
        FURI_LOG_D(TAG, "Sleep lock %sactivated", is_sleep_locked ? "" : "de");

        instance->is_sleep_locked = is_sleep_locked;

        if(!is_sleep_locked) {
            instance->holdoff_start_tick = furi_get_tick();
        }

        low_power_update_sleep_timer(instance);
    }
}

typedef void (*LowPowerApiMessageHandler)(LowPower* instance, const LowPowerApiMessage* message);

static void
    low_power_lock_api_message_handler(LowPower* instance, const LowPowerApiMessage* message) {
    UNUSED(message);

    instance->lock_count++;
    low_power_exit_standby(instance);
    low_power_update_sleep_lock(instance);
}

static void
    low_power_unlock_api_message_handler(LowPower* instance, const LowPowerApiMessage* message) {
    UNUSED(message);

    if(instance->lock_count > 0) {
        instance->lock_count--;
    }
    if(instance->lock_count == 0) {
        low_power_enter_standby(instance);
    }
    low_power_update_sleep_lock(instance);
}

static void low_power_get_sleep_settings_api_message_handler(
    LowPower* instance,
    const LowPowerApiMessage* message) {
    *message->sleep_settings = instance->settings.sleep;
}

static void low_power_set_sleep_settings_api_message_handler(
    LowPower* instance,
    const LowPowerApiMessage* message) {
    const bool was_holdoff_enabled =
        (instance->settings.sleep.mode == LowPowerModeSleepAfterHoldoff);

    instance->settings.sleep = *message->sleep_settings;
    instance->settings_dirty = true;

    // Sleep only became possible now, so the holdoff starts now, not at the unlock
    if(!was_holdoff_enabled && (instance->settings.sleep.mode == LowPowerModeSleepAfterHoldoff)) {
        instance->holdoff_start_tick = furi_get_tick();
    }

    low_power_update_sleep_timer(instance);
    furi_event_loop_timer_start(instance->setting_save_timer, SETTINGS_SAVE_DELAY_MS);
}

static const LowPowerApiMessageHandler low_power_api_message_handlers[] = {
    [LowPowerApiMessageTypeLock] = low_power_lock_api_message_handler,
    [LowPowerApiMessageTypeUnlock] = low_power_unlock_api_message_handler,
    [LowPowerApiMessageTypeGetSleepSettings] = low_power_get_sleep_settings_api_message_handler,
    [LowPowerApiMessageTypeSetSleepSettings] = low_power_set_sleep_settings_api_message_handler,
};

static_assert(COUNT_OF(low_power_api_message_handlers) == LowPowerApiMessageTypeMAX);

static void low_power_sleep_api_queue_callback(FuriEventLoopObject* object, void* context) {
    LowPower* instance = context;
    furi_assert(instance);
    furi_assert(object == instance->api_queue);

    LowPowerApiMessage message;
    furi_check(
        furi_message_queue_get(instance->api_queue, &message, FuriWaitForever) == FuriStatusOk);
    furi_check(message.type < LowPowerApiMessageTypeMAX);

    low_power_api_message_handlers[message.type](instance, &message);

    if(message.api_lock) {
        api_lock_unlock(message.api_lock);
    }
}

static void low_power_custom_event_callback(uint32_t events, void* context) {
    furi_assert(context);
    LowPower* instance = context;

    if(events & LowPowerCustomEventUsbStateChanged) {
        FURI_LOG_D(TAG, "USB %sconnected", instance->is_usb_connected ? "" : "dis");
        low_power_update_sleep_lock(instance);
    }
}

// Must never wait or drop events
static void low_power_power_state_callback(const void* item, void* context) {
    furi_assert(item);
    furi_assert(context);

    LowPower* instance = context;
    const PowerState* state = item;

    if(state->is_usb_connected != instance->is_usb_connected) {
        instance->is_usb_connected = state->is_usb_connected;
        furi_event_loop_set_custom_event(instance->event_loop, LowPowerCustomEventUsbStateChanged);
    }
}

static LowPower* low_power_alloc(void) {
    LowPower* instance = malloc(sizeof(LowPower));
    instance->api_queue = furi_message_queue_alloc(API_QUEUE_SIZE, sizeof(LowPowerApiMessage));
    instance->lock_count = 1; // Locked by default
    instance->is_sleep_locked = true;

    instance->back_display = furi_record_open(RECORD_BACK_DISPLAY);
    instance->front_display = furi_record_open(RECORD_FRONT_DISPLAY);
    instance->light_sensor = furi_record_open(RECORD_LIGHT_SENSOR);
    instance->power = furi_record_open(RECORD_POWER);

    low_power_exit_standby(instance);

    instance->event_loop = furi_event_loop_alloc();
    furi_event_loop_subscribe_message_queue(
        instance->event_loop,
        instance->api_queue,
        FuriEventLoopEventIn,
        low_power_sleep_api_queue_callback,
        instance);

    instance->sleep_holdoff_timer = furi_event_loop_timer_alloc(
        instance->event_loop,
        low_power_sleep_holdoff_timer_callback,
        FuriEventLoopTimerTypeOnce,
        instance);

    instance->setting_save_timer = furi_event_loop_timer_alloc(
        instance->event_loop,
        low_power_setting_save_timer_callback,
        FuriEventLoopTimerTypeOnce,
        instance);

    furi_event_loop_set_custom_event_callback(
        instance->event_loop, low_power_custom_event_callback, instance);

    furi_state_subscribe(
        power_get_state(instance->power), low_power_power_state_callback, instance);

    if(!low_power_settings_load(&instance->settings)) {
        FURI_LOG_E(TAG, "Failed to load settings");
    }

    return instance;
}

int32_t low_power_srv(void* arg) {
    UNUSED(arg);
    LowPower* instance = low_power_alloc();
    furi_record_create(RECORD_LOW_POWER, instance);
    furi_event_loop_run(instance->event_loop);

    return 0;
}
