#include "low_power.h"

#include <back_display/back_display.h>
#include <front_display/front_display.h>
#include <light_sensor/light_sensor.h>
#include <power/power_service/power.h>

#include <toolbox/api_lock.h>

#include <stdatomic.h>

#include "settings/settings.h"

#define TAG "LowPower"

#define API_QUEUE_SIZE         (8)
#define SETTINGS_SAVE_DELAY_MS (5000)

typedef enum {
    LowPowerApiMessageTypeLock,
    LowPowerApiMessageTypeUnlock,
    LowPowerApiMessageTypeGetSleepSettings,
    LowPowerApiMessageTypeSetSleepSettings,
    LowPowerApiMessageTypeMAX,
} LowPowerApiMessageType;

typedef enum {
    LowPowerCustomEventUsbStateChanged = (1 << 0),
} LowPowerCustomEvent;

typedef struct {
    LowPowerApiMessageType type;
    FuriApiLock api_lock;
    union {
        LowPowerSleepSettings* sleep_settings;
    };
} LowPowerApiMessage;

struct LowPower {
    LightSensor* light_sensor;
    BackDisplaySrv* back_display;
    FrontDisplaySrv* front_display;
    Power* power;

    FuriEventLoop* event_loop;
    FuriMessageQueue* api_queue;
    FuriEventLoopTimer* sleep_holdoff_timer;
    FuriEventLoopTimer* setting_save_timer;

    bool settings_dirty;
    LowPowerSettings settings;
    uint32_t lock_count;
    bool is_sleep_locked;
    uint32_t holdoff_start_tick;
    // Written from the Power service thread
    atomic_bool is_usb_connected;
};
