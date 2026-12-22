#include "../unit_tests.h"
#include <js_runner/js_runner.h>
#include <stdatomic.h>
#include <storage/storage.h>
#include <string.h>

#define APP_ID "app.busy.js_test"

#define SCRIPT_FILE UNIT_TESTS_PATH("test.js")

#define MODULE1_FILE UNIT_TESTS_PATH("mod1.js")
#define MODULE2_FILE UNIT_TESTS_PATH("mod2.js")

#define HEAP_SIZE 4096

static bool create_file(Storage* storage, const char* path, const char* data) {
    File* file = storage_file_alloc(storage);
    bool result = false;
    do {
        if(!storage_file_open(file, path, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
            break;
        }

        if(storage_file_write(file, data, strlen(data)) != strlen(data)) {
            break;
        }

        if(!storage_file_close(file)) {
            break;
        }

        result = true;
    } while(0);

    storage_file_free(file);
    return result;
}

static void js_console_cb(
    JsRunnerConsoleSeverity severity,
    const char* buf,
    size_t size,
    JsRunnerConsoleSeparator separator,
    void* context) {
    UNUSED(severity);

    char* out_buf = context;
    size_t out_buf_len = strlen(out_buf);
    memcpy(out_buf + out_buf_len, buf, size);
    switch(separator) {
    case JsRunnerConsoleSeparatorNone:
        break;
    case JsRunnerConsoleSeparatorSpace:
        out_buf[out_buf_len + size] = ' ';
        break;
    case JsRunnerConsoleSeparatorNewline:
        out_buf[out_buf_len + size] = '\n';
        break;
    }
}

static JsRunnerError run_and_join(
    const char* path,
    JsRunnerConsoleOutCallback console_write_cb,
    void* console_write_context) {
    JsRunnerError result = JsRunnerErrorNone;

    JsRunner* js_runner = furi_record_open(RECORD_JS_RUNNER);
    do {
        JsRunnerContextInitResult context_init_result = js_runner_context_alloc(
            js_runner, APP_ID, HEAP_SIZE, console_write_cb, console_write_context);
        if(context_init_result.error != JsRunnerErrorNone) {
            result = context_init_result.error;
            break;
        }
        do {
            JsRunnerRunResult run_result =
                js_runner_run(context_init_result.handle, path, NULL, NULL);
            if(run_result.error != JsRunnerErrorNone) {
                result = run_result.error;
                break;
            }
            result = js_runner_join(run_result.handle, FuriWaitForever);
        } while(false);
        js_runner_context_free(context_init_result.handle);
    } while(false);
    furi_record_close(RECORD_JS_RUNNER);
    return result;
}

MU_TEST(js_tests_console) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    mu_check(create_file(storage, SCRIPT_FILE, "console.log(\"flipppper\");"));
    furi_record_close(RECORD_STORAGE);

    char buf[64] = {0};

    mu_assert_int_eq(JsRunnerErrorNone, run_and_join(SCRIPT_FILE, js_console_cb, buf));

    mu_assert_string_eq("flipppper\n", buf);
}

MU_TEST(js_tests_local_storage) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    mu_check(create_file(
        storage,
        SCRIPT_FILE,
        "localStorage.clear();"
        "localStorage.setItem('hello', 'world');"
        "localStorage.setItem('storage', 'test');"
        "let ok = true;"
        "ok = ok && localStorage.length === 2;"
        "ok = ok && localStorage.getItem('hello') === 'world';"
        "ok = ok && localStorage.getItem('storage') === 'test';"
        "ok = ok && localStorage.key(0) !== null;"
        "ok = ok && localStorage.key(1) !== null;"
        "ok = ok && localStorage.key(2) === null;"
        "if(ok) { console.log('OK'); }"));

    char buf[64] = {0};

    mu_assert_int_eq(JsRunnerErrorNone, run_and_join(SCRIPT_FILE, js_console_cb, buf));

    mu_assert_string_eq("OK\n", buf);

    buf[0] = 0;

    mu_check(create_file(
        storage,
        SCRIPT_FILE,
        "let ok = true;"
        "ok = ok && localStorage.length === 2;"
        "ok = ok && localStorage.getItem('hello') === 'world';"
        "ok = ok && localStorage.getItem('storage') === 'test';"
        "localStorage.removeItem('storage');"
        "ok = ok && localStorage.length === 1;"
        "ok = ok && localStorage.getItem('hello') === 'world';"
        "ok = ok && localStorage.getItem('storage') === null;"
        "if(ok) { console.log('OK'); }"));

    mu_assert_int_eq(JsRunnerErrorNone, run_and_join(SCRIPT_FILE, js_console_cb, buf));

    mu_assert_string_eq("OK\n", buf);

    furi_record_close(RECORD_STORAGE);
}

MU_TEST(js_tests_modules) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    mu_check(create_file(
        storage,
        MODULE1_FILE,
        "import { hello } from './mod2.js'; console.log(\"module\"); hello(\"flipper\");"));
    mu_check(create_file(storage, MODULE2_FILE, "export function hello(arg) {console.log(arg);}"));
    furi_record_close(RECORD_STORAGE);

    char buf[64] = {0};

    mu_assert_int_eq(JsRunnerErrorNone, run_and_join(MODULE1_FILE, js_console_cb, buf));

    mu_assert_string_eq("module\nflipper\n", buf);
}

static void interval_test_js_console_cb(
    JsRunnerConsoleSeverity severity,
    const char* buf,
    size_t size,
    JsRunnerConsoleSeparator separator,
    void* context) {
    UNUSED(severity);
    UNUSED(separator);

    FuriMessageQueue* queue = context;

    FuriString* string = furi_string_alloc_printf("%.*s", size, buf);
    furi_message_queue_put(queue, &string, FuriWaitForever);
}

static int32_t set_interval_thread_cb(void* context) {
    JsRunnerError error = run_and_join(SCRIPT_FILE, interval_test_js_console_cb, context);
    FURI_LOG_D("JsTest", "run returned %d", error);
    return error;
}

static void set_interval_check_output(FuriMessageQueue* queue, bool* success) {
    FuriString* console_string = NULL;
    FuriStatus status;

    status = furi_message_queue_get(queue, &console_string, furi_ms_to_ticks(1000));
    mu_assert_int_eq(FuriStatusOk, status);
    mu_assert_string_eq("Hello 0", furi_string_get_cstr(console_string));
    furi_string_free(console_string);

    status = furi_message_queue_get(queue, &console_string, furi_ms_to_ticks(50));
    mu_assert_int_eq(FuriStatusErrorTimeout, status);

    status = furi_message_queue_get(queue, &console_string, furi_ms_to_ticks(200));
    mu_assert_int_eq(FuriStatusOk, status);
    mu_assert_string_eq("Hello 1", furi_string_get_cstr(console_string));
    furi_string_free(console_string);

    status = furi_message_queue_get(queue, &console_string, furi_ms_to_ticks(300));
    mu_assert_int_eq(FuriStatusErrorTimeout, status);

    FURI_LOG_D("JsTest", "all strings ok");

    *success = true;
}

MU_TEST(js_tests_set_interval) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    mu_check(create_file(
        storage,
        SCRIPT_FILE,
        "let count = 0; let id = undefined;"
        "function callback() {"
        "    if(count == 2) {"
        "        clearInterval(id);"
        "    } else {"
        "        console.log('Hello ' + count);"
        "        count++;"
        "    }"
        "}"
        "id = setInterval(callback, 200);"));
    furi_record_close(RECORD_STORAGE);

    FuriMessageQueue* queue = furi_message_queue_alloc(4, sizeof(FuriString*));

    FuriThread* thread =
        furi_thread_alloc_ex("js_set_interval_test", 8192, set_interval_thread_cb, queue);

    furi_thread_start(thread);

    bool success = false;
    set_interval_check_output(queue, &success);

    furi_thread_join(thread);
    mu_assert_int_eq(JsRunnerErrorNone, furi_thread_get_return_code(thread));
    furi_thread_free(thread);

    furi_message_queue_free(queue);

    mu_check(success);
}

MU_TEST(js_tests_handle) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    mu_check(create_file(storage, SCRIPT_FILE, "undefined;"));
    furi_record_close(RECORD_STORAGE);

    JsRunner* instance = furi_record_open(RECORD_JS_RUNNER);
    JsRunnerContextInitResult result1 =
        js_runner_context_alloc(instance, APP_ID, HEAP_SIZE, NULL, NULL);
    mu_assert_int_eq(JsRunnerErrorNone, result1.error);
    mu_assert_not_null(result1.handle);
    JsRunnerContextInitResult result2 =
        js_runner_context_alloc(instance, APP_ID, HEAP_SIZE, NULL, NULL);
    mu_assert_int_eq(JsRunnerErrorResource, result2.error);
    mu_assert_null(result2.handle);

    JsRunnerRunResult run_result1 = js_runner_run(result1.handle, SCRIPT_FILE, NULL, NULL);
    mu_assert_int_eq(JsRunnerErrorNone, run_result1.error);
    mu_assert_not_null(run_result1.handle);

    JsRunnerRunResult run_result2 = js_runner_run(result1.handle, SCRIPT_FILE, NULL, NULL);
    mu_assert_int_eq(JsRunnerErrorResource, run_result2.error);
    mu_assert_null(run_result2.handle);

    mu_assert_int_eq(JsRunnerErrorNone, js_runner_join(run_result1.handle, FuriWaitForever));

    JsRunnerRunResult run_result3 = js_runner_run(result1.handle, SCRIPT_FILE, NULL, NULL);
    mu_assert_int_eq(JsRunnerErrorNone, run_result3.error);
    mu_assert_not_null(run_result3.handle);

    mu_assert_int_eq(JsRunnerErrorNone, js_runner_join(run_result3.handle, FuriWaitForever));

    js_runner_context_free(result1.handle);

    furi_record_close(RECORD_JS_RUNNER);
}

static void event_callback(const JsRunnerEvent* event, void* context) {
    if(event->type == JsRunnerEventTypeScriptFinished) {
        bool* done = context;
        *done = true;
    }
}

MU_TEST(js_tests_callback) {
    JsRunner* instance = furi_record_open(RECORD_JS_RUNNER);

    JsRunnerContextInitResult result =
        js_runner_context_alloc(instance, APP_ID, HEAP_SIZE, NULL, NULL);
    mu_assert_int_eq(JsRunnerErrorNone, result.error);
    mu_assert_not_null(result.handle);

    bool done = false;
    JsRunnerRunResult run_result =
        js_runner_run_snippet(result.handle, "2+2", false, event_callback, &done);
    mu_assert_int_eq(JsRunnerErrorNone, run_result.error);
    mu_assert_not_null(run_result.handle);

    mu_assert_int_eq(JsRunnerErrorNone, js_runner_join(run_result.handle, FuriWaitForever));

    mu_check(done);

    js_runner_context_free(result.handle);

    furi_record_close(RECORD_JS_RUNNER);
}

#define DISPLAY_HEAP_SIZE             (16 * 1024)
#define DISPLAY_CONSOLE_BUFFER_SIZE   (256)
#define DISPLAY_JOIN_TIMEOUT_MS       (1000)
#define DISPLAY_KEEP_ALIVE_TIMEOUT_MS (300)

typedef struct {
    JsRunnerError setup_error;
    JsRunnerError join_error;
    JsRunnerError abort_join_error;
    bool has_fatal_error;
    bool is_skipped;
} DisplayTestResult;

// After a fatal error the script's thread stays suspended and its context cannot be freed:
// every later test must fail instead of touching JsRunner
static bool display_test_is_runner_stuck = false;

// Fails the test if the script could not run, or stopped on a fatal error such as running out of memory
#define DISPLAY_TEST_ASSERT_RAN(result)                                                      \
    do {                                                                                     \
        mu_assert(!(result).is_skipped, "Not run: an earlier test left JsRunner stuck");     \
        mu_assert(                                                                           \
            !(result).has_fatal_error,                                                       \
            "JerryScript fatal error, e.g. out of heap: JsRunner is unusable until reboot"); \
        mu_assert_int_eq(JsRunnerErrorNone, (result).setup_error);                           \
    } while(false)

static void display_test_fatal_callback(const void* message, void* context) {
    UNUSED(message);
    atomic_bool* has_fatal_error = context;
    furi_assert(has_fatal_error);
    atomic_store(has_fatal_error, true);
}

// Joins with a timeout and aborts on timeout, so that a script that never ends fails the test.
// Returns false if the script's thread could not be stopped.
static bool display_test_execute(
    JsRunnerContextHandle* context,
    uint32_t timeout_ms,
    DisplayTestResult* result) {
    const JsRunnerRunResult run_result = js_runner_run(context, SCRIPT_FILE, NULL, NULL);
    result->setup_error = run_result.error;

    bool is_stopped = (run_result.error != JsRunnerErrorNone);

    if(!is_stopped) {
        result->join_error = js_runner_join(run_result.handle, furi_ms_to_ticks(timeout_ms));

        if(result->join_error == JsRunnerErrorTimeout) {
            js_runner_abort(run_result.handle);
            result->abort_join_error =
                js_runner_join(run_result.handle, furi_ms_to_ticks(DISPLAY_JOIN_TIMEOUT_MS));
        }

        is_stopped = (result->join_error == JsRunnerErrorNone) ||
                     (result->abort_join_error == JsRunnerErrorNone);
    }

    return is_stopped;
}

static DisplayTestResult
    display_test_run(const char* script, char* console_buf, uint32_t timeout_ms) {
    DisplayTestResult result = {
        .setup_error = JsRunnerErrorNone,
        .join_error = JsRunnerErrorNone,
        .abort_join_error = JsRunnerErrorNone,
    };
    atomic_bool has_fatal_error = false;

    JsRunner* js_runner = furi_record_open(RECORD_JS_RUNNER);
    FuriPubSub* fatal_pubsub = js_runner_get_fatal_pubsub(js_runner);
    FuriPubSubSubscription* fatal_subscription =
        furi_pubsub_subscribe(fatal_pubsub, display_test_fatal_callback, &has_fatal_error);

    do {
        // The stuck script may still hold its file open, and writing it would block forever
        if(display_test_is_runner_stuck) {
            result.is_skipped = true;
            break;
        }

        Storage* storage = furi_record_open(RECORD_STORAGE);
        furi_check(create_file(storage, SCRIPT_FILE, script));
        furi_record_close(RECORD_STORAGE);

        const JsRunnerContextInitResult context_result = js_runner_context_alloc(
            js_runner, APP_ID, DISPLAY_HEAP_SIZE, js_console_cb, console_buf);
        result.setup_error = context_result.error;

        if(context_result.error != JsRunnerErrorNone) {
            break;
        }

        if(display_test_execute(context_result.handle, timeout_ms, &result)) {
            js_runner_context_free(context_result.handle);
        } else {
            display_test_is_runner_stuck = true;
        }
    } while(false);

    furi_pubsub_unsubscribe(fatal_pubsub, fatal_subscription);
    furi_record_close(RECORD_JS_RUNNER);

    result.has_fatal_error = atomic_load(&has_fatal_error);

    return result;
}

MU_TEST(js_tests_display_surface_api) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, condition) { if(!condition) failures.push(name); }"
        "function throws(fn, type) {"
        "    try { fn(); } catch(e) { return e.constructor === type; }"
        "    return false;"
        "}"
        "const back = display.createSurface('back');"
        "check('back size', back.width === 148 && back.height === 80);"
        "check('reopen', throws(() => display.createSurface('back'), Error));"
        "check('display name', throws(() => display.createSurface('side'), TypeError));"
        "check('no display', throws(() => display.createSurface(), TypeError));"
        "check('arg count', throws(() => back.fillRect(0, 0, 1), TypeError));"
        "check('color type', throws(() => back.fillRect(0, 0, 1, 1, '#fff'), TypeError));"
        "check('color max', throws(() => back.setPixel(0, 0, 0x1000000), RangeError));"
        "check('color min', throws(() => back.setPixel(0, 0, -1), RangeError));"
        "check('color int', throws(() => back.setPixel(0, 0, 1.5), RangeError));"
        "check('nan', throws(() => back.setPixel(NaN, 0, 0), TypeError));"
        "check('infinity', throws(() => back.drawLine(0, 0, Infinity, 0, 0), TypeError));"
        "check('this', throws(() => back.present.call({}), TypeError));"
        "back.clear();"
        "back.clear(0x123456);"
        "back.fillRect(-10, -10, 1e12, 5.7, 0xFFFFFF);"
        "back.strokeRect(1.5, 2.5, -1e20, 3, 0x808080);"
        "back.drawLine(-1e9, 0, 1e9, 80, 0x808080);"
        "back.setPixel(147, 79, 0xFFFFFF);"
        "back.present();"
        "back.present();"
        "back.destroy();"
        "back.destroy();"
        "check('destroyed', throws(() => back.present(), Error));"
        "check('destroyed draw', throws(() => back.clear(), Error));"
        "const front = display.createSurface('front');"
        "check('front size', front.width === 72 && front.height === 16);"
        "front.fillRect(0, 0, 72, 16, 0xFF0000);"
        "front.present();"
        "front.destroy();"
        "display.createSurface('back').destroy();"
        "console.log(failures.length === 0 ? 'OK' : 'FAIL ' + failures.join());",
        buf,
        DISPLAY_JOIN_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
}

MU_TEST(js_tests_display_put_pixels) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, condition) { if(!condition) failures.push(name); }"
        "function throws(fn, type) {"
        "    try { fn(); } catch(e) { return e.constructor === type; }"
        "    return false;"
        "}"
        "const s = display.createSurface('front');"
        "const typed = new Uint32Array(72 * 16).fill(0x123456);"
        "const plain = Array(72 * 2).fill(0x654321);"
        "check('arg count', throws(() => s.putPixels(0, 0, 1, 1), TypeError));"
        "check('data type', throws(() => s.putPixels(0, 0, 1, 1, 'x'), TypeError));"
        "check('typed kind', throws(() => s.putPixels(0, 0, 1, 1, new Int32Array(1)), TypeError));"
        "check('size zero', throws(() => s.putPixels(0, 0, 0, 1, plain), RangeError));"
        "check('size int', throws(() => s.putPixels(0, 0, 1.5, 1, plain), RangeError));"
        "check('size nan', throws(() => s.putPixels(0, 0, NaN, 1, plain), TypeError));"
        "check('short plain', throws(() => s.putPixels(0, 0, 72, 3, plain), RangeError));"
        "check('short typed', throws(() => s.putPixels(0, 0, 2, 1, new Uint32Array(1)), RangeError));"
        "check('plain color', throws(() => s.putPixels(0, 0, 1, 1, [0x1000000]), RangeError));"
        "check('typed color', throws(() => s.putPixels(0, 0, 1, 1, new Uint32Array([0x1000000])), RangeError));"
        "check('plain type', throws(() => s.putPixels(0, 0, 1, 1, ['x']), TypeError));"
        "check('plain int', throws(() => s.putPixels(0, 0, 1, 1, [1.5]), RangeError));"
        "check('plain hole', throws(() => s.putPixels(0, 0, 2, 1, [0, , 0]), TypeError));"
        "class Stop extends Error {}"
        "const throwing = [0, 0];"
        "Object.defineProperty(throwing, 1, { get() { throw new Stop(); } });"
        "check('getter throws', throws(() => s.putPixels(0, 0, 2, 1, throwing), Stop));"
        "s.putPixels(0, 0, 72, 16, typed);"
        "s.putPixels(0, 7.5, 72, 2, plain);"
        "s.putPixels(-0.5, -8.5, 72, 15, new Uint32Array(typed.buffer, 4, 72 * 16 - 1).subarray(0, 72 * 15));"
        "s.putPixels(1e12, 0, 72, 2, plain);"
        "s.putPixels(0, -1e12, 72, 16, typed);"
        "s.present();"
        "const destroying = [0, 0];"
        "Object.defineProperty(destroying, 1, { get() { s.destroy(); return 0; } });"
        "check('getter destroys', throws(() => s.putPixels(0, 0, 2, 1, destroying), Error));"
        "check('destroyed', throws(() => s.putPixels(0, 0, 1, 1, [0]), Error));"
        "display.createSurface('front').destroy();"
        "console.log(failures.length === 0 ? 'OK' : 'FAIL ' + failures.join());",
        buf,
        DISPLAY_JOIN_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
}

MU_TEST(js_tests_display_surface_keeps_app_alive) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "display.createSurface('front');"
        "console.log('open');",
        buf,
        DISPLAY_KEEP_ALIVE_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorTimeout, result.join_error);
    mu_assert_int_eq(JsRunnerErrorNone, result.abort_join_error);
    mu_assert_string_eq("open\n", buf);
}

MU_TEST(js_tests_display_surface_closed_on_exception) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "display.createSurface('back');"
        "throw new Error('stop');",
        buf,
        DISPLAY_JOIN_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
}

MU_TEST_SUITE(js_test_suite) {
    MU_RUN_TEST(js_tests_console);
    MU_RUN_TEST(js_tests_modules);
    MU_RUN_TEST(js_tests_set_interval);
    MU_RUN_TEST(js_tests_local_storage);
    MU_RUN_TEST(js_tests_handle);
    MU_RUN_TEST(js_tests_callback);
    MU_RUN_TEST(js_tests_display_surface_api);
    MU_RUN_TEST(js_tests_display_put_pixels);
    MU_RUN_TEST(js_tests_display_surface_keeps_app_alive);
    MU_RUN_TEST(js_tests_display_surface_closed_on_exception);
}

int run_minunit_js_test(void) {
    MU_RUN_SUITE(js_test_suite);
    return MU_EXIT_CODE;
}
