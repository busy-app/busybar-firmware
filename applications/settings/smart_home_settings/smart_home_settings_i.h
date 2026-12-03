/**
 * @brief Matter settings UI
 */

#pragma once

#include <furi.h>

#include <matter/matter.h>
#include <desktop/desktop.h>
#include <gui/gui.h>
#include <front_display/front_display.h>
#include <back_display/back_display.h>
#include <status_lights/status_lights.h>
#include <brightness_control/brightness_control.h>
#include <wifi/wifi.h>
#include <furi_hal_rtc.h>

#include <gui/scene_manager.h>
#include <gui/modules/nav_bar.h>
#include <gui/modules/flex_layout.h>
#include <settings_helpers/gui_params.h>

#include "scenes/smart_home_scenes.h"

#include "../wifi_settings/wifi_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RECORD_MATTER_SETTINGS_STATUS_ACK "smart_home_settings_status_ack"

typedef struct {
    time_t user_knowledge_timestamp;
} MatterStatusAck;

void smart_home_settings_acknowledge_status(MatterStatusAck* status_ack);

typedef enum {
    AppEventAboutToExit,

    AppEventMatterCommStart,
    AppEventMatterCommComplete,
    AppEventMatterCommFail,

    AppEventRequiredWifiNotAvailable,

    AppEventSceneEventsStart,
} AppEvent;

#define THIS_SETTINGS_APP "smart_home_settings"
#define ASSETS_PATH(path) EXT_PATH("apps_assets/" THIS_SETTINGS_APP) "/" path
#define IMG_PATH(path)    ASSETS_PATH("images") "/" path
#define ANIM_PATH(path)   ASSETS_PATH("animations") "/" path

typedef struct {
    FuriEventLoop* event_loop;
    FuriMessageQueue* input_queue;
    FuriMessageQueue* event_queue;
    SceneManager* scene_manager;

    Matter* matter;
    FuriPubSubSubscription* matter_subscription;
    Desktop* desktop;
    Gui* gui;
    FrontDisplaySrv* front_display;
    BackDisplaySrv* back_display;
    StatusLights* status_lights;
    BrightnessControl* brightness_control;
    Wifi* wifi;
    MatterStatusAck* status_ack;

    Widget* front_scene_window;

    FlexLayout* back_container;
    NavBar* back_nav_bar;
    Widget* back_scene_window;

    bool is_pop_location_after_matter_pair;
    FuriString* token_short_id;
} SmartHomeSettings;

void smart_home_settings_send_custom_event(SmartHomeSettings* instance, uint32_t event);

bool smart_home_settings_check_wifi_connectivity(SmartHomeSettings* instance);

bool smart_home_settings_exit_if_last(SmartHomeSettings* instance);

#ifdef __cplusplus
}
#endif
