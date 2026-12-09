#include "low_power.h"

#include <back_display/back_display.h>
#include <front_display/front_display.h>
#include <light_sensor/light_sensor.h>
#include <power/power_service/power.h>
#include <wifi/wifi.h>

#include <toolbox/api_lock.h>

#include "settings/settings.h"

#define TAG "LowPower"

#define API_QUEUE_SIZE         (2)
#define SETTINGS_SAVE_DELAY_MS (5000)

typedef enum {
    LowPowerApiMessageTypeLock,
    LowPowerApiMessageTypeUnlock,
    LowPowerApiMessageTypeGetSleepSettings,
    LowPowerApiMessageTypeSetSleepSettings,
    LowPowerApiMessageTypeMAX,
} LowPowerApiMessageType;

typedef enum {
    LowPowerLockSelectStandby = (1 << 0),
    LowPowerLockSelectSleep = (1 << 1),
} LowPowerLockSelect;

typedef struct {
    LowPowerApiMessageType type;
    FuriApiLock api_lock;
    union {
        LowPowerLockSelect lock_select;
        LowPowerSleepSettings* sleep_settings;
    };
} LowPowerApiMessage;

struct LowPower {
    LightSensor* light_sensor;
    BackDisplaySrv* back_display;
    FrontDisplaySrv* front_display;
    Power* power;
    Wifi* wifi;

    FuriEventLoop* event_loop;
    FuriMessageQueue* api_queue;
    FuriEventLoopTimer* sleep_holdoff_timer;
    FuriEventLoopTimer* setting_save_timer;

    bool settings_dirty;
    LowPowerSettings settings;
    uint32_t standby_lock_count;
    uint32_t sleep_lock_count;

    // Accessed from one particular external thread without locking. Do not use from main thread.
    bool was_usb_connected;
};

void low_power_lock_specific(LowPower* instance, LowPowerLockSelect select, bool nonblocking);
void low_power_unlock_specific(LowPower* instance, LowPowerLockSelect select, bool nonblocking);
