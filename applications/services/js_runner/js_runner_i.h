/**
 * @file js_runner_i.h
 *
 * @brief Javascript app runner - private declarations
 */
#pragma once
#include "js_runner.h"
#include "js_util.h"
#include "js_runner_types.h"
#include <furi/furi.h>
#include <storage/storage.h>
#include <path.h>
#include <fetch/fetch.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
#include <jerryscript.h>
#pragma GCC diagnostic pop

// #define JS_DEBUG

#if defined(JS_DEBUG)
#define JS_TRACE(...) FURI_LOG_D(TAG, __VA_ARGS__)
#else
#define JS_TRACE(...)
#endif

// A periodic timer needs a non-zero period: the event loop divides the elapsed time by it
#define MIN_INTERVAL_DELAY_MS 1.0f
#define MIN_TIMEOUT_DELAY_MS  0.0f
// Timer ids are positive, as in browsers: clearInterval(undefined) must not match a timer
#define FIRST_INTERVAL_ID     1U
#define MAX_FETCH_MESSAGES    32
#define MAX_COMMAND_MESSAGES  4

#define APP_THREAD_STACK_SIZE (8 * 1024)

#define JS_RUNNER_APP_FLAG_IDLE 1

#define PTR_HASH(p) ((size_t)(p))

extern JsRunnerStaticContext js_runner_static_context;

#define WITH_JS_RUNNER_APP(APP, BLOCK)                         \
    do {                                                       \
        JsRunnerApp* APP = js_runner_static_context.app;       \
        furi_assert(APP->thread == furi_thread_get_current()); \
        BLOCK                                                  \
    } while(false)

#define JS_ARG(n)              (args[(n)])
#define JS_ARG_OR_UNDEFINED(n) (args_count > (n) ? args[(n)] : jerry_undefined())

void js_runner_app_stop_if_done(JsRunnerApp* app);
// For functions called from JS: the callback that calls them may start another task before it returns
void js_runner_app_stop_if_done_later(JsRunnerApp* instance);
void js_run_jobs(void);

/** @brief Allocate Jerryscript context for current thread. This function is used by jerryscript glue.
 *
 * Jerryscript uses global context. JsRunner keeps track of jerryscript context, allocating a separate context instance for each thread.
 */
size_t js_runner_thread_context_alloc(size_t context_size);

/** @brief Free Jerryscript context for current thread. This function is used by jerryscript glue.
 *
 * Jerryscript uses global context. JsRunner keeps track of jerryscript context, allocating a separate context instance for each thread.
 * */
void js_runner_thread_context_free(void);

/** @brief Get Jerryscript context for current thread. This function is used by jerryscript glue.
 *
 * Jerryscript uses global context. JsRunner keeps track of jerryscript context, allocating a separate context instance for each thread.
 * */
void* js_runner_thread_context_get(void);

void js_runner_handle_fatal_error(jerry_fatal_code_t code);

/** @brief Get root path of the current JS app (folder containing entry point).
 * This function is used by jerryscript glue.
 *
 * @return true if root path (and file operations) is available, false otherwise */
bool js_runner_get_root_path(FuriString* path);

void js_runner_add_fetch_op(JsRunnerApp* app, JsFetch* fetch);
void js_runner_del_fetch_op(JsRunnerApp* app, JsFetch* fetch);

const char* js_runner_app_get_id(const JsRunnerApp* app);

void js_runner_heap_destructor(void* object, void* user_p);

/** @brief Get Fetch instance associated with this app.
 *
 * @param app JS app instance.
 * @return Fetch instance
 */
Fetch* js_runner_get_fetch(JsRunnerApp* app);

/** @brief Defer execution of a callback until before jerry_cleanup. */
void js_runner_defer(JsRunnerApp* app, JsRunnerDeferredCallback cb, void* context);

/** @brief Cancel a deferred callback execution */
void js_runner_cancel_defer(JsRunnerApp* app, JsRunnerDeferredCallback cb, void* context);

/** @brief Keep an object owned by another garbage-collected object until after GC completes and then call a callback on it.
 *
 * @param[in] app JS app instance.
 * @param[in] object the object to keep and eventually resolve.
 * @param[in] callback callback to call on object.
 */
void js_runner_orphan_object(
    JsRunnerApp* app,
    jerry_value_t object,
    JsRunnerOrphanedCallback callback);
