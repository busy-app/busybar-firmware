#include "js_runner_i.h"
#include "js_fetch.h"
#include "js_interval.h"
#include "js_input.h"
#include "js_display.h"
#include "js_console.h"
#include "js_local_storage.h"
#include "js_url.h"
#include "js_headers.h"
#include "js_request.h"
#include "js_response.h"
#include "js_stubs.h"
#include <js_app/js_app_common.h>

#define TAG "JsRunner"

JsRunnerStaticContext js_runner_static_context = {
    .app = NULL,
    .is_running = ATOMIC_FLAG_INIT,
};

static bool js_runner_process_orphans(JsRunnerApp* app);
static void js_runner_free_orphans(JsRunnerApp* app);

size_t js_runner_thread_context_alloc(size_t context_size) {
    size_t alloc_size = 0;
    WITH_JS_RUNNER_APP(app, {
        furi_check(!app->jrs_context);
        alloc_size = context_size + app->heap_size;
        app->jrs_context = malloc(alloc_size);
    });
    return alloc_size;
}

void js_runner_thread_context_free(void) {
    WITH_JS_RUNNER_APP(app, {
        furi_check(app->jrs_context);
        free(app->jrs_context);
        app->jrs_context = NULL;
    });
}

void* js_runner_thread_context_get(void) {
    void* result = NULL;
    WITH_JS_RUNNER_APP(app, {
        furi_assert(app->jrs_context);
        result = app->jrs_context;
    });
    return result;
}

void js_runner_handle_fatal_error(jerry_fatal_code_t code) {
    JsRunnerFatal error = JsRunnerFatalGeneric;
    switch(code) {
    case JERRY_FATAL_OUT_OF_MEMORY:
        error = JsRunnerFatalOutOfMemory;
        break;
    default:
        error = JsRunnerFatalGeneric;
        break;
    }
    JsRunner* instance = furi_record_open(RECORD_JS_RUNNER);
    furi_pubsub_publish(instance->fatal_pubsub, &error);
    furi_record_close(RECORD_JS_RUNNER);
}

FuriPubSub* js_runner_get_fatal_pubsub(JsRunner* instance) {
    return instance->fatal_pubsub;
}

bool js_runner_get_root_path(FuriString* path) {
    bool result = false;
    WITH_JS_RUNNER_APP(app, {
        if(app->root_path) {
            furi_string_set(path, app->root_path);
            result = true;
        }
    });
    return result;
}

static bool has_active_fetch(JsRunnerAppFetch* instance) {
    for(size_t i = 0; i != FetchArray_size(instance->fetches); ++i) {
        if(*FetchArray_cget(instance->fetches, i)) {
            return true;
        }
    }
    return false;
}

static bool has_active_interval(JsRunnerAppInterval* instance) {
    return !IntervalDict_empty_p(instance->intervals);
}

static bool has_active_input(JsRunnerAppInput* input) {
    return input->subscribed;
}

static bool app_has_background_tasks(JsRunnerApp* app) {
    return !app->script_evaluation_done || has_active_interval(&app->interval) ||
           has_active_fetch(&app->fetch) || has_active_input(&app->input) ||
           js_runner_app_display_has_surfaces(&app->display);
}

static void js_runner_notify(JsRunnerApp* app, JsRunnerEventType event_type, JsRunnerError error) {
    JsRunnerExecutionHandle* handle = app->execution_handle;

    if((handle != NULL) && (handle->event_callback != NULL)) {
        const JsRunnerEvent event = {
            .type = event_type,
            .error = error,
        };

        handle->event_callback(&event, handle->event_callback_context);
    }
}

void js_runner_app_stop_if_done(JsRunnerApp* app) {
    if(!app_has_background_tasks(app)) {
        JS_TRACE("No more tasks");
        js_runner_notify(app, JsRunnerEventTypeScriptFinished, JsRunnerErrorNone);
        furi_event_flag_set(app->is_idle, JS_RUNNER_APP_FLAG_IDLE);
    }
}

static void js_runner_app_stop_if_done_callback(void* context) {
    JsRunnerApp* instance = context;
    furi_assert(instance);

    // An earlier check may have finished the script already: report it only once
    if((furi_event_flag_get(instance->is_idle) & JS_RUNNER_APP_FLAG_IDLE) == 0) {
        js_runner_app_stop_if_done(instance);
    }
}

void js_runner_app_stop_if_done_later(JsRunnerApp* instance) {
    furi_event_loop_pend_callback(
        instance->event_loop, js_runner_app_stop_if_done_callback, instance);
}

void js_run_jobs(void) {
    JsRunnerApp* app = js_runner_static_context.app;
    furi_assert(app);

    for(;;) {
        if(app->should_terminate) {
            break;
        }

        bool should_continue = false;

        jerry_value_t jobs_result = jerry_run_jobs();
        if(jerry_value_is_exception(jobs_result)) {
            FURI_LOG_E(TAG, "Exception when running jobs");
            if(jerry_value_is_abort(jobs_result)) {
                FURI_LOG_E(TAG, "Must terminate");
            } else {
                should_continue = true;
            }
        }

        jerry_value_free(jobs_result);

        if(js_runner_process_orphans(app)) {
            should_continue = true;
        }

        if(!should_continue) {
            break;
        }
    }
}

static void fetch_event_queue_callback(FuriEventLoopObject* object, void* context) {
    UNUSED(object);
    JsRunnerApp* app = context;
    JsFetchEvent event;
    furi_check(furi_message_queue_get(app->fetch.event_queue, &event, 0) == FuriStatusOk);
    js_fetch_process_event(&event);
    js_run_jobs();
}

typedef void (*CommandQueueHandler)(JsRunnerApp* app, JsRunnerAppCommand* cmd);

static void send_command_message(JsRunnerContextHandle* handle, const JsRunnerAppCommand* message);

static void abort_cmd_handler(JsRunnerApp* app, JsRunnerAppCommand* cmd);
static void run_file_cmd_handler(JsRunnerApp* app, JsRunnerAppCommand* cmd);
static void run_snippet_cmd_handler(JsRunnerApp* app, JsRunnerAppCommand* cmd);
static void quit_cmd_handler(JsRunnerApp* app, JsRunnerAppCommand* cmd);

static const CommandQueueHandler command_handlers[] = {
    [JsRunnerAppCommandTypeAbort] = abort_cmd_handler,
    [JsRunnerAppCommandTypeRunFile] = run_file_cmd_handler,
    [JsRunnerAppCommandTypeQuit] = quit_cmd_handler,
    [JsRunnerAppCommandTypeRunSnippet] = run_snippet_cmd_handler,
};
static_assert(COUNT_OF(command_handlers) == JsRunnerAppCommandTypeMax);

static void app_terminate_from_app_thread(JsRunnerApp* app);
static void js_runner_run_deferred(JsRunnerApp* app);

static void command_queue_callback(FuriEventLoopObject* object, void* context) {
    UNUSED(object);
    JsRunnerApp* app = context;
    JsRunnerAppCommand cmd;
    furi_check(furi_message_queue_get(app->command_queue, &cmd, 0) == FuriStatusOk);
    CommandQueueHandler handler = command_handlers[cmd.type];
    furi_check(handler);
    handler(app, &cmd);
}

static void js_runner_app_console_init(
    JsRunnerAppConsole* console,
    JsRunnerConsoleOutCallback console_out_cb,
    void* console_cb_context) {
    console->callback = console_out_cb;
    console->callback_context = console_cb_context;
}

static void js_runner_app_interval_init(JsRunnerAppInterval* interval) {
    interval->last_id = FIRST_INTERVAL_ID;
    IntervalDict_init(interval->intervals);
}

static void js_runner_app_interval_deinit(JsRunnerAppInterval* interval) {
    IntervalDict_clear(interval->intervals);
}

static void js_runner_app_fetch_init(JsRunnerAppFetch* fetch) {
    FetchArray_init(fetch->fetches);
    fetch->event_queue = furi_message_queue_alloc(MAX_FETCH_MESSAGES, sizeof(JsFetchEvent));
}

static void js_runner_app_fetch_deinit(JsRunnerAppFetch* fetch) {
    furi_check(!has_active_fetch(fetch));

    FetchArray_clear(fetch->fetches);
    furi_message_queue_free(fetch->event_queue);
}

typedef struct AppThreadParams {
    JsRunner* instance;
    FuriString* app_id;
    size_t heap_size;
    JsRunnerConsoleOutCallback console_write_cb;
    void* console_write_context;
    FuriMessageQueue* command_queue;

    JsRunnerContextHandle** out_handle;
    FuriApiLock out_handle_lock;
} AppThreadParams;

static AppThreadParams* app_thread_params_alloc(
    JsRunner* instance,
    const char* app_id,
    size_t heap_size,
    JsRunnerConsoleOutCallback console_write_cb,
    void* console_write_context,
    FuriMessageQueue* command_queue,
    JsRunnerContextHandle** out_handle) {
    AppThreadParams* params = malloc(sizeof(AppThreadParams));
    params->instance = instance;
    params->app_id = furi_string_alloc_set(app_id);
    params->heap_size = heap_size;
    params->console_write_cb = console_write_cb;
    params->console_write_context = console_write_context;
    params->command_queue = command_queue;

    params->out_handle = out_handle;
    params->out_handle_lock = api_lock_alloc_locked();

    return params;
}
static void app_thread_params_free(AppThreadParams* params) {
    furi_string_free(params->app_id);
    free(params);
}

static void js_runner_app_init(JsRunnerApp* app, const AppThreadParams* params) {
    JS_TRACE("app init");

    app->app_id = params->app_id;
    app->thread = furi_thread_get_current();
    app->fetch_service = NULL;
    app->command_queue = params->command_queue;
    app->script_evaluation_done = false;
    app->should_terminate = false;
    atomic_flag_clear(&app->is_execution_handle_taken);
    app->execution_handle = NULL;
    app->heap_size = params->heap_size;
    app->jrs_context = NULL;
    app->event_loop = furi_event_loop_alloc();

    app->root_path = NULL;
    app->is_idle = furi_event_flag_alloc();
    furi_event_flag_set(app->is_idle, JS_RUNNER_APP_FLAG_IDLE);

    js_runner_app_console_init(
        &app->console, params->console_write_cb, params->console_write_context);
    js_runner_app_interval_init(&app->interval);
    js_runner_app_fetch_init(&app->fetch);
    js_runner_app_input_init(&app->input);
    js_runner_app_display_init(&app->display);
    furi_event_loop_subscribe_message_queue(
        app->event_loop,
        app->fetch.event_queue,
        FuriEventLoopEventIn,
        fetch_event_queue_callback,
        app);

    furi_event_loop_subscribe_message_queue(
        app->event_loop, app->command_queue, FuriEventLoopEventIn, command_queue_callback, app);

    OrphanedList_init(app->orphaned);
    DeferredList_init(app->deferred);
}

static void js_runner_app_deinit(JsRunnerApp* app) {
    JS_TRACE("app deinit");
    furi_event_loop_maybe_unsubscribe(app->event_loop, app->input.input_queue);
    furi_event_loop_unsubscribe(app->event_loop, app->command_queue);
    furi_event_loop_unsubscribe(app->event_loop, app->fetch.event_queue);
    furi_event_loop_free(app->event_loop);
    js_runner_app_input_deinit(&app->input);
    js_runner_app_display_deinit(&app->display);
    if(app->root_path) {
        furi_string_free(app->root_path);
    }
    js_runner_app_interval_deinit(&app->interval);
    js_runner_app_fetch_deinit(&app->fetch);
    furi_event_flag_free(app->is_idle);

    furi_assert(OrphanedList_empty_p(app->orphaned));
    OrphanedList_clear(app->orphaned);

    furi_assert(DeferredList_empty_p(app->deferred));
    DeferredList_clear(app->deferred);

    if(app->fetch_service) {
        fetch_free(app->fetch_service);
    }
}

static void js_runner_app_set_root_path(JsRunnerApp* app, const char* script_path) {
    if(app->root_path) {
        furi_string_free(app->root_path);
        app->root_path = NULL;
    }
    if(script_path) {
        app->root_path = furi_string_alloc();
        path_extract_dirname(script_path, app->root_path);
    }
}

void js_runner_heap_destructor(void* object, void* user_p) {
    UNUSED(user_p);
    free(object);
}

static void arraybuffer_free_callback(
    jerry_arraybuffer_type_t buffer_type,
    uint8_t* buffer_p,
    uint32_t buffer_size,
    void* arraybuffer_user_p,
    void* user_p) {
    UNUSED(buffer_type);
    UNUSED(user_p);
    JS_TRACE("free arraybuffer");
    if(arraybuffer_user_p != NULL) {
        JsRunnerArrayBufferInfo* info = arraybuffer_user_p;
        info->destructor(info->data);
        free(info);
    } else {
        jerry_heap_free(buffer_p, buffer_size);
    }
}

static void
    external_string_free_callback(jerry_char_t* string_p, jerry_size_t string_size, void* user_p) {
    UNUSED(string_size);
    JS_TRACE("free external string");
    if(user_p) {
        JsRunnerExternalDataDestructor destructor = user_p;
        destructor(string_p, user_p);
    }
}

static jerry_value_t engine_halt_callback(void* user_p) {
    JsRunnerApp* app = user_p;
    if(app->should_terminate) {
        JS_TRACE("terminate!");
        return jerry_string_sz("aborted");
    } else {
        return jerry_undefined();
    }
}

static bool parser_halt_callback(void* user_p) {
    JsRunnerApp* app = user_p;
    if(app->should_terminate) {
        JS_TRACE("terminate!");
        return true;
    } else {
        return false;
    }
}

void js_runner_add_fetch_op(JsRunnerApp* app, JsFetch* fetch) {
    JS_TRACE("Add fetch operation");
    for(size_t i = 0; i != FetchArray_size(app->fetch.fetches); ++i) {
        JsFetch** cell = FetchArray_get(app->fetch.fetches, i);
        if(*cell == NULL) {
            *cell = fetch;
            return;
        }
    }
    FetchArray_push_back(app->fetch.fetches, fetch);
}

void js_runner_del_fetch_op(JsRunnerApp* app, JsFetch* fetch) {
    bool found = false;
    JS_TRACE("Delete fetch operation");
    for(size_t i = 0; i != FetchArray_size(app->fetch.fetches); ++i) {
        JsFetch** cell = FetchArray_get(app->fetch.fetches, i);
        if(*cell == fetch) {
            *cell = NULL;
            found = true;
            break;
        }
    }
    furi_check(found);
    js_runner_app_stop_if_done(app);
}

const char* js_runner_app_get_id(const JsRunnerApp* app) {
    return furi_string_get_cstr(app->app_id);
}

JsRunnerContextHandle*
    context_handle_alloc(JsRunner* instance, JsRunnerApp* app, FuriMessageQueue* command_queue) {
    JsRunnerContextHandle* handle = malloc(sizeof(JsRunnerContextHandle));

    handle->instance = instance;
    handle->app = app;
    handle->command_queue = command_queue;
    handle->thread = furi_thread_get_current();

    return handle;
}

static int32_t app_thread_callback(void* context) {
    AppThreadParams* params = context;

    JsRunnerApp app;
    *params->out_handle = context_handle_alloc(params->instance, &app, params->command_queue);
    js_runner_app_init(&app, params);
    js_runner_static_context.app = &app;

    jerry_init(JERRY_INIT_EMPTY);
    jerry_halt_handler(1, engine_halt_callback, &app);
    jerry_parser_halt_handler(parser_halt_callback, &app);
    jerry_arraybuffer_allocator(NULL, arraybuffer_free_callback, NULL);
    jerry_string_external_on_free(external_string_free_callback);

    js_setup_console(&app.console);
    js_setup_input_methods();
    js_setup_display();
    js_setup_interval_methods();
    js_setup_url();
    js_setup_headers();
    js_setup_request();
    js_setup_response();
    js_setup_fetch();
    js_setup_local_storage();
    js_setup_stubs();

    api_lock_unlock(params->out_handle_lock);

    furi_event_loop_run(app.event_loop);

    js_runner_run_deferred(&app);
    js_runner_free_orphans(&app);

    jerry_cleanup();
    js_runner_app_deinit(&app);
    js_runner_static_context.app = NULL;
    atomic_flag_clear(&js_runner_static_context.is_running);

    app_thread_params_free(params);
    return 0;
}

JsRunnerContextInitResult js_runner_context_alloc(
    JsRunner* instance,
    const char* app_id,
    size_t heap_size,
    JsRunnerConsoleOutCallback console_write_cb,
    void* console_write_context) {
    if(!js_app_is_valid_id(app_id)) {
        return (JsRunnerContextInitResult){
            .error = JsRunnerErrorInvalidAppId,
            .handle = NULL,
        };
    }
    if(atomic_flag_test_and_set(&js_runner_static_context.is_running)) {
        return (JsRunnerContextInitResult){
            .error = JsRunnerErrorResource,
            .handle = NULL,
        };
    }

    FuriMessageQueue* command_queue =
        furi_message_queue_alloc(MAX_COMMAND_MESSAGES, sizeof(JsRunnerAppCommand));
    JsRunnerContextHandle* handle = NULL;
    AppThreadParams* params = app_thread_params_alloc(
        instance,
        app_id,
        heap_size,
        console_write_cb,
        console_write_context,
        command_queue,
        &handle);

    FuriThread* thread = furi_thread_alloc_ex(
        app_id ? app_id : "JsApp", APP_THREAD_STACK_SIZE, app_thread_callback, params);
    furi_thread_start(thread);

    api_lock_wait_unlock_and_free(params->out_handle_lock);

    return (JsRunnerContextInitResult){.error = JsRunnerErrorNone, .handle = handle};
}

void js_runner_context_free(JsRunnerContextHandle* handle) {
    JS_TRACE("Stopping the thread");
    if(atomic_flag_test_and_set(&handle->app->is_execution_handle_taken)) {
        furi_check(!"Execution handles must be joined before calling js_runner_context_free");
    }
    JsRunnerAppCommand cmd = {.type = JsRunnerAppCommandTypeQuit};
    furi_message_queue_put(handle->command_queue, &cmd, FuriWaitForever);
    furi_thread_join(handle->thread);
    furi_thread_free(handle->thread);
    furi_message_queue_free(handle->command_queue);
    free(handle);
}

static JsRunnerExecutionHandle* execution_handle_alloc(
    JsRunnerContextHandle* parent,
    JsRunnerEventCallback event_callback,
    void* context) {
    if(atomic_flag_test_and_set(&parent->app->is_execution_handle_taken)) {
        return NULL;
    }
    JsRunnerExecutionHandle* handle = malloc(sizeof(JsRunnerExecutionHandle));
    handle->app = parent->app;
    handle->context_handle = parent;
    handle->event_callback = event_callback;
    handle->event_callback_context = context;
    handle->app->execution_handle = handle;
    handle->app->should_terminate = false;
    return handle;
}

static void execution_handle_free(JsRunnerExecutionHandle* handle) {
    handle->app->execution_handle = NULL;
    atomic_flag_clear(&handle->app->is_execution_handle_taken);
    free(handle);
}

JsRunnerRunResult js_runner_run(
    JsRunnerContextHandle* handle,
    const char* path,
    JsRunnerEventCallback event_callback,
    void* context) {
    FURI_LOG_I(TAG, "Running script: %s", path);

    JsRunnerError result = JsRunnerErrorNone;
    JsRunnerExecutionHandle* exec_handle = NULL;
    do {
        exec_handle = execution_handle_alloc(handle, event_callback, context);
        if(!exec_handle) {
            result = JsRunnerErrorResource;
            break;
        }

        JsRunnerAppCommand cmd = {
            .type = JsRunnerAppCommandTypeRunFile,
            .lock = api_lock_alloc_locked(),
            .result = &result,
            .run_file =
                {
                    .path = path,
                    .context_handle = handle,
                },
        };

        send_command_message(handle, &cmd);
        if(result != JsRunnerErrorNone) {
            execution_handle_free(exec_handle);
            exec_handle = NULL;
        }
    } while(false);

    return (JsRunnerRunResult){
        .error = result,
        .handle = exec_handle,
    };
}

JsRunnerRunResult js_runner_run_snippet(
    JsRunnerContextHandle* handle,
    const char* code,
    bool print_result,
    JsRunnerEventCallback event_callback,
    void* context) {
    JsRunnerError result = JsRunnerErrorNone;
    JsRunnerExecutionHandle* exec_handle = NULL;
    do {
        exec_handle = execution_handle_alloc(handle, event_callback, context);
        if(!exec_handle) {
            result = JsRunnerErrorResource;
            break;
        }

        JsRunnerAppCommand cmd = {
            .type = JsRunnerAppCommandTypeRunSnippet,
            .lock = api_lock_alloc_locked(),
            .result = &result,
            .run_snippet =
                {
                    .code = code,
                    .print_result = print_result,
                    .context_handle = handle,
                },
        };

        send_command_message(handle, &cmd);
        if(result != JsRunnerErrorNone) {
            execution_handle_free(exec_handle);
            exec_handle = NULL;
        }
    } while(false);

    return (JsRunnerRunResult){
        .error = result,
        .handle = exec_handle,
    };
}

JsRunnerError js_runner_join(JsRunnerExecutionHandle* handle, uint32_t timeout) {
    uint32_t wait_result = furi_event_flag_wait(
        handle->app->is_idle, JS_RUNNER_APP_FLAG_IDLE, FuriFlagNoClear, timeout);

    JsRunnerError result = JsRunnerErrorNone;
    if(wait_result == JS_RUNNER_APP_FLAG_IDLE) {
        execution_handle_free(handle);
    } else if((FuriStatus)wait_result == FuriStatusErrorTimeout) {
        result = JsRunnerErrorTimeout;
    } else {
        furi_check(false);
    }
    return result;
}

static JsRunner* js_runner_alloc(void) {
    JsRunner* instance = malloc(sizeof(JsRunner));
    instance->event_loop = furi_event_loop_alloc();
    instance->fatal_pubsub = furi_pubsub_alloc();
    furi_record_create(RECORD_JS_RUNNER, instance);
    return instance;
}

static void abort_fetches(JsRunnerAppFetch* instance) {
    for(size_t i = 0; i != FetchArray_size(instance->fetches); ++i) {
        JsFetch* fetch = *FetchArray_cget(instance->fetches, i);
        if(fetch) {
            js_fetch_abort(fetch);
        }
    }
}

static void abort_intervals(JsRunnerApp* app) {
    JS_TRACE("abort intervals");
    while(!IntervalDict_empty_p(app->interval.intervals)) {
        IntervalDict_it_t iter;
        IntervalDict_it(iter, app->interval.intervals);
        uint32_t id = IntervalDict_ref(iter)->key;
        js_interval_abort(app, id);
    }
}

static void abort_inputs(JsRunnerApp* app) {
    js_runner_app_input_abort(&app->input);
}

static void unlock_with_result(JsRunnerAppCommand* cmd, JsRunnerError result) {
    if(cmd->result) {
        *cmd->result = result;
    }
    if(cmd->lock) {
        api_lock_unlock(cmd->lock);
    }
}

static void abort_cmd_handler(JsRunnerApp* app, JsRunnerAppCommand* cmd) {
    furi_check(cmd->type == JsRunnerAppCommandTypeAbort);
    app_terminate_from_app_thread(app);
    js_runner_app_stop_if_done(app);
}

static void run_file_cmd_handler(JsRunnerApp* app, JsRunnerAppCommand* cmd) {
    furi_check(cmd->type == JsRunnerAppCommandTypeRunFile);

    if((furi_event_flag_get(app->is_idle) & JS_RUNNER_APP_FLAG_IDLE) == 0) {
        unlock_with_result(cmd, JsRunnerErrorResource);
        return;
    }

    app->script_evaluation_done = false;

    bool unlocked = false;
    bool set_idle_flag = false;
    JsRunnerError ret = JsRunnerErrorNone;
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* f = storage_file_alloc(storage);
    js_runner_app_set_root_path(app, cmd->run_file.path);
    do {
        if(!storage_file_open(f, cmd->run_file.path, FSAM_READ, FSOM_OPEN_EXISTING)) {
            ret = JsRunnerErrorFilesystem;
            break;
        }
        uint64_t file_size = storage_file_size(f);
        if((file_size == 0) || (file_size > JS_RUNNER_MAX_SCRIPT_SIZE)) {
            ret = JsRunnerErrorFilesystem;
            break;
        }
        char* buf = malloc(file_size);
        if(storage_file_read(f, buf, file_size) != file_size) {
            ret = JsRunnerErrorFilesystem;
            free(buf);
            break;
        }

        FuriString* path_furi = furi_string_alloc_set_str(cmd->run_file.path);
        FuriString* filename_furi = furi_string_alloc();
        path_extract_filename(path_furi, filename_furi, false);
        jerry_value_t source_name = js_utf8_string(filename_furi);
        furi_string_free(filename_furi);
        furi_string_free(path_furi);

        // Parsing and evaluating the script can take an arbitrary amount of time.
        // Unlocking to let the API caller proceed.
        furi_event_flag_clear(app->is_idle, JS_RUNNER_APP_FLAG_IDLE);
        unlock_with_result(cmd, JsRunnerErrorNone);
        unlocked = true;
        set_idle_flag = true;

        jerry_parse_options_t parse_options = {
            .options = JERRY_PARSE_HAS_SOURCE_NAME | JERRY_PARSE_MODULE,
            .source_name = source_name,
        };

        jerry_value_t parse_result =
            jerry_parse((const jerry_char_t*)buf, file_size, &parse_options);
        free(buf);

        do {
            if(jerry_value_is_exception(parse_result)) {
                if(js_exception_is_null(parse_result)) {
                    FURI_LOG_E(TAG, "Error parsing script: possibly out of memory");
                    js_runner_notify(
                        app, JsRunnerEventTypeScriptFinished, JsRunnerErrorOutOfMemory);
                } else {
                    js_log_exception(TAG, "Error parsing script", parse_result);
                    js_runner_notify(
                        app, JsRunnerEventTypeScriptFinished, JsRunnerErrorParseException);
                }
                break;
            }

            jerry_value_t link_result = jerry_module_link(parse_result, NULL, NULL);
            if(jerry_value_is_exception(link_result)) {
                if(js_exception_is_null(link_result)) {
                    FURI_LOG_E(TAG, "Error linking modules: possibly out of memory");
                    js_runner_notify(
                        app, JsRunnerEventTypeScriptFinished, JsRunnerErrorOutOfMemory);
                } else {
                    js_log_exception(TAG, "Error linking modules", link_result);
                    js_runner_notify(
                        app, JsRunnerEventTypeScriptFinished, JsRunnerErrorParseException);
                }
                jerry_value_free(link_result);
                break;
            }

            set_idle_flag = false;

            js_runner_notify(app, JsRunnerEventTypeScriptStarted, JsRunnerErrorNone);

            jerry_value_t evaluate_result = jerry_module_evaluate(parse_result);
            if(jerry_value_is_exception(evaluate_result)) {
                js_log_exception(TAG, "Error running script", evaluate_result);
                app_terminate_from_app_thread(app);
            }

            js_run_jobs();
            app->script_evaluation_done = true;
            js_runner_app_stop_if_done(app);

            jerry_value_free(evaluate_result);
            jerry_value_free(link_result);
        } while(false);

        jerry_value_free(parse_result);
        jerry_value_free(source_name);
    } while(false);

    js_runner_app_set_root_path(app, NULL);
    storage_file_free(f);
    furi_record_close(RECORD_STORAGE);

    if(!unlocked) {
        unlock_with_result(cmd, ret);
    }
    if(set_idle_flag) {
        furi_event_flag_set(app->is_idle, JS_RUNNER_APP_FLAG_IDLE);
    }
}

static void console_print(
    JsRunnerApp* app,
    JsRunnerConsoleSeverity severity,
    const char* message,
    JsRunnerConsoleSeparator separator) {
    if(app->console.callback) {
        app->console.callback(
            severity, message, strlen(message), separator, app->console.callback_context);
    }
}

static void run_snippet_cmd_handler(JsRunnerApp* app, JsRunnerAppCommand* cmd) {
    furi_check(cmd->type == JsRunnerAppCommandTypeRunSnippet);

    if((furi_event_flag_get(app->is_idle) & JS_RUNNER_APP_FLAG_IDLE) == 0) {
        unlock_with_result(cmd, JsRunnerErrorResource);
        return;
    }

    app->script_evaluation_done = false;

    bool unlocked = false;
    JsRunnerError ret = JsRunnerErrorNone;
    jerry_parse_options_t parse_options = {
        .options = 0,
    };
    jerry_value_t parsed_script = jerry_parse(
        (const jerry_char_t*)cmd->run_snippet.code, strlen(cmd->run_snippet.code), &parse_options);

    do {
        if(jerry_value_is_exception(parsed_script)) {
            FuriString* error = js_get_exception_string(parsed_script);
            console_print(
                app,
                JsRunnerConsoleSeverityError,
                furi_string_get_cstr(error),
                JsRunnerConsoleSeparatorNewline);
            furi_string_free(error);
            ret = JsRunnerErrorParseException;
            break;
        }

        furi_event_flag_clear(app->is_idle, JS_RUNNER_APP_FLAG_IDLE);
        unlock_with_result(cmd, JsRunnerErrorNone);
        unlocked = true;

        js_runner_notify(app, JsRunnerEventTypeScriptStarted, JsRunnerErrorNone);

        jerry_value_t result = jerry_run(parsed_script);
        if(cmd->run_snippet.print_result && !jerry_value_is_exception(result)) {
            jerry_value_t string = jerry_value_to_string(result);
            jerry_value_free(result);
            result = string;
        }

        if(jerry_value_is_exception(result)) {
            FuriString* error = js_get_exception_string(result);
            console_print(
                app,
                JsRunnerConsoleSeverityError,
                furi_string_get_cstr(error),
                JsRunnerConsoleSeparatorNewline);
            furi_string_free(error);
            app_terminate_from_app_thread(app);
        } else if(cmd->run_snippet.print_result) {
            char* str = js_string_to_c_string(result);
            console_print(app, JsRunnerConsoleSeverityLog, str, JsRunnerConsoleSeparatorNewline);
            free(str);
        }
        jerry_value_free(result);
        js_run_jobs();
        app->script_evaluation_done = true;
        js_runner_app_stop_if_done(app);
    } while(false);
    jerry_value_free(parsed_script);
    if(!unlocked) {
        unlock_with_result(cmd, ret);
    }
}

static void quit_cmd_handler(JsRunnerApp* app, JsRunnerAppCommand* cmd) {
    furi_check(cmd->type == JsRunnerAppCommandTypeQuit);
    furi_check(furi_event_flag_get(app->is_idle) & JS_RUNNER_APP_FLAG_IDLE);
    furi_event_loop_stop(app->event_loop);
}

static void app_terminate_from_app_thread(JsRunnerApp* app) {
    app->should_terminate = true;
    abort_inputs(app);
    abort_fetches(&app->fetch);
    abort_intervals(app);
    js_runner_app_display_abort(&app->display);
}

static void app_terminate_from_another_thread(JsRunnerApp* app) {
    if(!app->should_terminate) {
        app->should_terminate = true;
        JsRunnerAppCommand cmd = {
            .type = JsRunnerAppCommandTypeAbort,
        };
        furi_message_queue_put(app->command_queue, &cmd, FuriWaitForever);
    }
}

static void
    send_command_message(JsRunnerContextHandle* handle, const JsRunnerAppCommand* message) {
    furi_check(
        furi_message_queue_put(handle->command_queue, message, FuriWaitForever) == FuriStatusOk);

    if(message->lock) {
        api_lock_wait_unlock_and_free(message->lock);
    }
}

void js_runner_abort(JsRunnerExecutionHandle* handle) {
    // Only single execution handle is available at a time: just checking if user owns it
    furi_check(handle);
    furi_check(handle->context_handle);

    JsRunnerApp* app = js_runner_static_context.app;
    app_terminate_from_another_thread(app);
}

void js_runner_abort_all(JsRunner* instance) {
    UNUSED(instance);
    if(!js_runner_static_context.app) {
        return;
    }
    app_terminate_from_another_thread(js_runner_static_context.app);
}

int32_t js_runner_srv(void* p) {
    UNUSED(p);

    FURI_LOG_I(TAG, "Service starting...");

    JsRunner* instance = js_runner_alloc();
    furi_event_loop_run(instance->event_loop);

    return 0;
}

static const char* const error_messages[] = {
    [JsRunnerErrorNone] = "OK",
    [JsRunnerErrorUnknown] = "Unknown error",
    [JsRunnerErrorFilesystem] = "Failed to read script file",
    [JsRunnerErrorOutOfMemory] = "Out of memory",
    [JsRunnerErrorParseException] = "Parse exception",
    [JsRunnerErrorInvalidAppId] = "Invalid App ID",
    [JsRunnerErrorResource] = "Out of resources",
    [JsRunnerErrorTimeout] = "Timeout",
};

static_assert(COUNT_OF(error_messages) == JsRunnerErrorMax);

const char* js_runner_get_error_message(JsRunnerError error) {
    if(error >= JsRunnerErrorMax) {
        return "Unknown";
    }
    return error_messages[error];
}

void js_runner_defer(JsRunnerApp* app, JsRunnerDeferredCallback cb, void* context) {
    DeferredList_push_back(app->deferred, (JsRunnerDeferred){.callback = cb, .context = context});
}

void js_runner_cancel_defer(JsRunnerApp* app, JsRunnerDeferredCallback cb, void* context) {
    bool found = false;
    DeferredList_it_t it;
    DeferredList_it(it, app->deferred);
    while(!DeferredList_end_p(it)) {
        const JsRunnerDeferred* item = DeferredList_cref(it);
        if(item->callback == cb && item->context == context) {
            DeferredList_remove(app->deferred, it);
            found = true;
            break;
        }
        DeferredList_next(it);
    }
    furi_assert(found);
}

static void js_runner_run_deferred(JsRunnerApp* app) {
    DeferredList_it_t it;
    DeferredList_it(it, app->deferred);
    while(!DeferredList_end_p(it)) {
        JS_TRACE("run deferred");
        const JsRunnerDeferred* item = DeferredList_cref(it);
        item->callback(item->context);
        DeferredList_next(it);
    }
    DeferredList_reset(app->deferred);
}

void js_runner_orphan_object(
    JsRunnerApp* app,
    jerry_value_t object,
    JsRunnerOrphanedCallback callback) {
    OrphanedList_push_back(
        app->orphaned,
        (JsRunnerOrphaned){
            .object = object,
            .callback = callback,
        });
}

static bool js_runner_process_orphans(JsRunnerApp* app) {
    bool result = false;
    while(!OrphanedList_empty_p(app->orphaned)) {
        JsRunnerOrphaned orphan;
        OrphanedList_pop_front(&orphan, app->orphaned);

        orphan.callback(orphan.object);
        result = true;
    }
    OrphanedList_reset(app->orphaned);
    return result;
}

static void js_runner_free_orphans(JsRunnerApp* app) {
    while(!OrphanedList_empty_p(app->orphaned)) {
        JsRunnerOrphaned orphan;
        OrphanedList_pop_front(&orphan, app->orphaned);

        jerry_value_free(orphan.object);
    }
    OrphanedList_reset(app->orphaned);
}

Fetch* js_runner_get_fetch(JsRunnerApp* app) {
    if(app->fetch_service == NULL) {
        app->fetch_service = fetch_alloc();
    }
    return app->fetch_service;
}
