#pragma once

#include "js_app_launcher.h"

#include <furi.h>

#include <gui/gui.h>
#include <gui/scene_manager.h>
#include <gui/modules/nav_bar.h>
#include <gui/modules/flex_layout.h>

#include <js_runner/js_runner.h>

#include <js_app/js_app.h>
#include <js_app/js_app_settings_storage.h>

#include <toolbox/api_lock.h>
#include <m-array.h>

#define TAG "JsAppLauncher"

#define JS_APP_LAUNCHER_APP_ID "js_app_launcher"
#define RECORD_JS_APP_LAUNCHER JS_APP_LAUNCHER_APP_ID

/*
 * Special suffix to be added to the JS application ID
 * to force JsAppLauncher to resume it (i.e. to skip the menu).
 *
 * Example: "app.busy.js_example" -> "app.busy.js_example+".
 */
#define JS_APP_LAUNCHER_ARG_RESUME "+"

typedef enum {
    JsAppLauncherShowStatusNone,
    JsAppLauncherShowStatusLoadFailed,
    JsAppLauncherShowStatusLoadFailedRepl,
    JsAppLauncherShowStatusApiVersionMismatch,
    JsAppLauncherShowStatusSettingsSchemaMissing,
    JsAppLauncherShowStatusSettingsSchemaInvalid,
    JsAppLauncherShowStatusSettingsStorageFailure,
    JsAppLauncherShowStatusSettingsLoadFailed,
    JsAppLauncherShowStatusSyntaxError,
    JsAppLauncherShowStatusProgramCrashed,

    JsAppLauncherShowStatusMax,
} JsAppLauncherShowStatus;

typedef enum {
    JsAppLauncherShowStatusTypeGeneralError,
    JsAppLauncherShowStatusTypeGeneralInfo,

    JsAppLauncherShowStatusTypesCount,
} JsAppLauncherShowStatusType;

typedef struct {
    JsAppLauncherShowStatusType type;
    struct {
        const char* front;
        const char* back;
    } primary;
    struct {
        const char* back;
    } auxiliary;
} JsAppLauncherShowStatusDesc;

typedef enum {
    JsAppLauncherApiMessageTypeInvalid,
    JsAppLauncherApiMessageTypeStop,
    JsAppLauncherApiMessageTypeGetAppId,
    JsAppLauncherApiMessageTypeMax,
} JsAppLauncherApiMessageType;

typedef struct {
    JsAppLauncherStopMode mode;
} JsAppLauncherApiMessageStop;

typedef struct {
    FuriString* app_id;
} JsAppLauncherApiMessageGetAppId;

typedef struct {
    JsAppLauncherApiMessageType type;
    JsAppLauncherStatus* status;
    FuriApiLock lock;
    union {
        JsAppLauncherApiMessageStop stop;
        JsAppLauncherApiMessageGetAppId get_app_id;
    };
} JsAppLauncherApiMessage;

typedef struct {
    const SettingProviderSetting* settings;
    size_t settings_count;
    const SettingProviderSetting* selected_setting;
} JsAppLauncherSceneSetupLevel;

ARRAY_DEF(JsAppLauncherSceneSetupLevels, JsAppLauncherSceneSetupLevel, M_POD_OPLIST)

typedef struct {
    FuriEventLoop* event_loop;
    FuriMessageQueue* input_queue;
    FuriMessageQueue* event_queue;
    FuriMessageQueue* api_queue;
    SceneManager* scene_manager;
    uint32_t input_sequence_num;
    Gui* gui;

    Widget* front_window;
    Widget* back_window;
    FlexLayout* back_container;
    NavBar* nav_bar;

    JsApp* js_app;
    JsAppInfo js_app_info;
    JsAppSettingsStorage* settings_storage;
    JsAppLauncherSceneSetupLevels_t setup_levels;
    JsAppLauncherShowStatus show_status;
    JsAppLauncherStartMode start_mode;
} JsAppLauncher;

typedef enum {
    JsAppLauncherCustomEventIndexMax = 0x7F,
    JsAppLauncherCustomEventScriptStarted,
    JsAppLauncherCustomEventScriptFinished,
    JsAppLauncherCustomEventSettingsChanged,
    JsAppLauncherCustomEventSettingsItemSelected,
    JsAppLauncherCustomEventLongBackPressed,
    JsAppLauncherCustomEventSceneExitRequested,
    JsAppLauncherCustomEventScriptErrorBase = 0x100,
    JsAppLauncherCustomEventScriptErrorMask = 0x0ff,
} JsAppLauncherCustomEvent;

static_assert(JsRunnerErrorMax <= JsAppLauncherCustomEventScriptErrorMask + 1);

void js_app_launcher_send_custom_event(JsAppLauncher* instance, uint32_t event);

const JsAppLauncherShowStatusDesc*
    js_app_launcher_get_show_status_desc(const JsAppLauncher* instance);

JsAppLauncherShowStatus
    js_app_launcher_translate_from_js_runner_error(JsRunnerError js_runner_error);

void js_app_launcher_api_unlock_message(
    JsAppLauncherApiMessage* api_message,
    JsAppLauncherStatus status);

void js_app_launcher_api_abort_pending_messages(JsAppLauncher* instance);
