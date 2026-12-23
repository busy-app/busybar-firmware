#pragma once

#include "js_runner.h"
#include <m-dict.h>
#include <m-array.h>
#include <m-list.h>
#include <m-deque.h>
#include <stdatomic.h>
#include <furi/furi.h>
#include <toolbox/api_lock.h>
#include <gui/gui.h>
#include <font_registry/font_registry.h>
#include <fetch/fetch.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
#include <jerryscript.h>
#pragma GCC diagnostic pop

typedef enum ChildStatus {
    ChildStatusNotYet,
    ChildStatusRunning,
    ChildStatusDone
} ChildStatus;

#define JS_RUNNER_MAX_SCRIPT_SIZE (250 * 1024)

typedef struct IntervalContext {
    bool once;
    FuriEventLoopTimer* timer;
    jerry_value_t callback;
} IntervalContext;

M_DICT_DEF2(IntervalDict, uint32_t, M_DEFAULT_OPLIST, IntervalContext, M_POD_OPLIST);
ARRAY_DEF(ByteArray, uint8_t);

typedef struct JsRunnerAppConsole {
    JsRunnerConsoleOutCallback callback;
    void* callback_context;
} JsRunnerAppConsole;

typedef struct JsRunnerAppInterval {
    IntervalDict_t intervals;
    uint32_t last_id;
} JsRunnerAppInterval;

typedef struct JsRunnerAppInput {
    Gui* gui;
    bool subscribed;
    jerry_value_t listen_handler;
    FuriMessageQueue* input_queue;
} JsRunnerAppInput;

typedef struct JsDisplaySurfaceObject JsDisplaySurfaceObject;

typedef struct JsRunnerAppDisplay {
    Gui* gui;
    JsDisplaySurfaceObject* surface_objects[GuiDisplayIdMax];
    jerry_value_t
        surface_prototype; /**< Methods of the surface and clip objects, made with the first one. */
    bool has_surface_prototype;
    uint32_t
        surfaces_created; /**< Tells the surfaces apart: a clip only draws on the one it was made from. */
    size_t images_size; /**< Decoded size of the loaded images, counted against the budget. */
    FontRegistry* font_registry;
    const lv_font_t* fonts[FontRegistryNamedFontMax]; /**< Loaded on first use, NULL until then. */
} JsRunnerAppDisplay;

typedef struct JsFetch JsFetch;
ARRAY_DEF(FetchArray, JsFetch*, M_PTR_OPLIST);
typedef struct JsRunnerAppFetch {
    FetchArray_t fetches;
    FuriMessageQueue* event_queue;
} JsRunnerAppFetch;

typedef enum JsRunnerAppCommandType {
    JsRunnerAppCommandTypeInvalid,
    JsRunnerAppCommandTypeAbort,
    JsRunnerAppCommandTypeRunFile,
    JsRunnerAppCommandTypeQuit,
    JsRunnerAppCommandTypeRunSnippet,

    JsRunnerAppCommandTypeMax,
} JsRunnerAppCommandType;

typedef struct JsRunnerAppCommandRun {
    const char* path;
    JsRunnerContextHandle* context_handle;
} JsRunnerAppCommandRunFile;

typedef struct JsRunnerAppCommandRunSnippet {
    const char* code;
    bool print_result;
    JsRunnerContextHandle* context_handle;
} JsRunnerAppCommandRunSnippet;

typedef struct JsRunnerAppCommand {
    JsRunnerAppCommandType type;
    FuriApiLock lock;
    JsRunnerError* result;

    union {
        JsRunnerAppCommandRunFile run_file;
        JsRunnerAppCommandRunSnippet run_snippet;
    };
} JsRunnerAppCommand;

typedef void (*JsRunnerDeferredCallback)(void* context);
typedef void (*JsRunnerOrphanedCallback)(jerry_value_t orphan);

typedef struct JsRunnerDeferred {
    JsRunnerDeferredCallback callback;
    void* context;
} JsRunnerDeferred;

typedef struct JsRunnerOrphaned {
    jerry_value_t object;
    JsRunnerOrphanedCallback callback;
} JsRunnerOrphaned;

ARRAY_DEF(DeferredList, JsRunnerDeferred, M_POD_OPLIST);

DEQUE_DEF(OrphanedList, JsRunnerOrphaned, M_POD_OPLIST);

typedef struct JsRunnerApp {
    const FuriString* app_id;
    FuriThread* thread;

    Fetch* fetch_service;

    size_t heap_size;
    void* jrs_context;
    FuriString* root_path;

    FuriEventFlag* is_idle; ///< This flag is set if no script is being run

    FuriEventLoop* event_loop;
    FuriMessageQueue* command_queue;

    bool script_evaluation_done; ///< Indicates that the initial evaluation of the script has completed
    _Atomic bool should_terminate; ///< Flag to terminate JS busy loops
    atomic_flag is_execution_handle_taken;
    JsRunnerExecutionHandle* execution_handle;

    JsRunnerAppConsole console;
    JsRunnerAppInterval interval;
    JsRunnerAppFetch fetch;
    JsRunnerAppInput input;
    JsRunnerAppDisplay display;

    OrphanedList_t orphaned;
    DeferredList_t deferred;
} JsRunnerApp;

typedef struct JsRunner {
    FuriEventLoop* event_loop;
    FuriMessageQueue* message_queue;
    FuriPubSub* fatal_pubsub;
} JsRunner;

typedef struct JsRunnerContextHandle {
    JsRunner* instance;
    JsRunnerApp* app;
    FuriThread* thread;
    FuriMessageQueue* command_queue;
} JsRunnerContextHandle;

typedef struct JsRunnerExecutionHandle {
    JsRunnerContextHandle* context_handle;
    JsRunnerApp* app;
    JsRunnerEventCallback event_callback;
    void* event_callback_context;
} JsRunnerExecutionHandle;

typedef struct JsRunnerStaticContext {
    atomic_flag is_running;
    JsRunnerApp* volatile app;
} JsRunnerStaticContext;

typedef void (*JsRunnerExternalDataDestructor)(void* object, void* user_p);

typedef void (*JsRunnerArrayBufferDestructor)(void* data);

typedef struct {
    void* data;
    JsRunnerArrayBufferDestructor destructor;
} JsRunnerArrayBufferInfo;
