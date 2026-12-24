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

MU_TEST(js_tests_display_clip) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, condition) { if(!condition) failures.push(name); }"
        "function throws(fn, type) {"
        "    try { fn(); } catch(e) { return e.constructor === type; }"
        "    return false;"
        "}"
        "function bounds(c) { return [c.x, c.y, c.width, c.height].join(); }"
        "const s = display.createSurface('front');"
        "check('surface bounds', bounds(s) === '0,0,72,16');"
        "const c = s.clip(10, 2, 20, 8);"
        "check('bounds', bounds(c) === '10,2,20,8');"
        "check('nested', bounds(c.clip(0, 0, 15, 100)) === '10,2,5,8');"
        "check('negative size', bounds(s.clip(30, 10, -10, -5)) === '20,5,10,5');"
        "check('fraction', bounds(s.clip(0.5, 0.5, 1, 1)) === '0,0,1,1');"
        "check('outside', s.clip(100, 100, 5, 5).width === 0 && s.clip(-9, 0, 5, 5).width === 0);"
        "check('methods', typeof c.drawText === 'function' && typeof c.clip === 'function');"
        "check('arg count', throws(() => s.clip(0, 0, 1), TypeError));"
        "check('arg type', throws(() => s.clip(0, 0, NaN, 1), TypeError));"
        "c.clear();"
        "c.clear(0x123456);"
        "c.fillRect(0, 0, 72, 16, 0xFF0000);"
        "c.strokeRect(5, 0, 30, 16, 0x00FF00);"
        "c.drawLine(0, 0, 71, 15, 0x0000FF);"
        "c.setPixel(11, 3, 0xFFFFFF);"
        "c.putPixels(0, 0, 72, 16, new Uint32Array(72 * 16).fill(0x808080));"
        "c.drawText('Clipped text', -5, 2, 'small', 0xFFFFFF);"
        "s.clip(0, 0, 0, 0).fillRect(0, 0, 72, 16, 0xFFFFFF);"
        "c.present();"
        "const kept = s.clip(0, 0, 8, 8);"
        "c.destroy();"
        "c.destroy();"
        "check('destroyed clip', throws(() => c.present(), Error));"
        "check('destroyed clip draw', throws(() => c.fillRect(0, 0, 1, 1, 0), Error));"
        "check('surface after clip', !throws(() => s.fillRect(0, 0, 1, 1, 0), Error));"
        "kept.fillRect(0, 0, 1, 1, 0);"
        "s.destroy();"
        "check('surface destroyed', throws(() => kept.fillRect(0, 0, 1, 1, 0), Error));"
        "check('clip of destroyed', throws(() => kept.clip(0, 0, 1, 1), Error));"
        "const next = display.createSurface('front');"
        "check('old clip on new surface', throws(() => kept.present(), Error));"
        "next.clip(0, 0, 4, 4).fillRect(0, 0, 4, 4, 0xFFFFFF);"
        "next.destroy();"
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

#define DISPLAY_APP_ASSETS_PATH   EXT_PATH("user_assets/" APP_ID)
#define DISPLAY_IMAGES_PATH       DISPLAY_APP_ASSETS_PATH "/images"
#define DISPLAY_IMAGE_PATH(name)  DISPLAY_IMAGES_PATH "/" name
#define DISPLAY_IMAGES_TIMEOUT_MS (3000)

#define DISPLAY_LVGL_HEADER_SIZE (12U)
#define DISPLAY_LVGL_MAGIC       (0x19U)
#define DISPLAY_LVGL_FORMAT_I1   (0x07U)
#define DISPLAY_LVGL_I1_PALETTE  (8U)
// 56 KiB when decoded: two of them fit in the image budget of an application, three do not
#define DISPLAY_BIG_IMAGE_SIZE   (120U)

// 3x2 RGBA: red, green and blue columns, the bottom row half transparent
static const uint8_t display_test_png[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00,
    0x00, 0x9D, 0x74, 0x66, 0x1A, 0x00, 0x00, 0x00, 0x19, 0x49, 0x44, 0x41, 0x54, 0x78,
    0xDA, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x0C, 0x19, 0xFE, 0x83, 0xC9, 0x06, 0x20,
    0xD1, 0x00, 0xE4, 0x34, 0x00, 0x00, 0x8E, 0x13, 0x0A, 0x78, 0xEA, 0x12, 0x96, 0x53,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

// LVGL binary image, 4x2 I1: header, black and white palette (B, G, R, A), 1 byte per row
static const uint8_t display_test_i1_image[] = {
    0x19, 0x07, 0x00, 0x00, 0x04, 0x00, 0x02, 0x00, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xA0, 0x50,
};

// LVGL binary image, 2x2 ARGB8888, which the decoder uses without converting it
static const uint8_t display_test_argb_image[] = {
    0x19, 0x10, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xFF, 0xFF, 0x00, 0xFF, 0x00, 0x80, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
};

static const char display_test_not_image[] = "not an image";

static void
    display_test_write_file(Storage* storage, const char* path, const void* data, size_t size) {
    File* file = storage_file_alloc(storage);

    furi_check(storage_file_open(file, path, FSAM_WRITE, FSOM_CREATE_ALWAYS));
    furi_check(storage_file_write(file, data, size) == size);

    storage_file_free(file);
}

static void display_test_write_big_image(Storage* storage) {
    const size_t stride = DISPLAY_BIG_IMAGE_SIZE / CHAR_BIT;
    const size_t data_offset = DISPLAY_LVGL_HEADER_SIZE + DISPLAY_LVGL_I1_PALETTE;
    const size_t file_size = data_offset + stride * DISPLAY_BIG_IMAGE_SIZE;

    uint8_t* file_data = malloc(file_size);
    const uint8_t header[DISPLAY_LVGL_HEADER_SIZE] = {
        DISPLAY_LVGL_MAGIC,
        DISPLAY_LVGL_FORMAT_I1,
        [4] = DISPLAY_BIG_IMAGE_SIZE,
        [6] = DISPLAY_BIG_IMAGE_SIZE,
        [8] = stride,
    };
    memcpy(file_data, header, sizeof(header));

    display_test_write_file(storage, DISPLAY_IMAGE_PATH("big.image"), file_data, file_size);
    free(file_data);
}

static void display_test_write_images(void) {
    Storage* storage = furi_record_open(RECORD_STORAGE);

    furi_check(storage_simply_mkpath(storage, DISPLAY_IMAGES_PATH));
    display_test_write_file(
        storage, DISPLAY_IMAGE_PATH("small.png"), display_test_png, sizeof(display_test_png));
    display_test_write_file(
        storage,
        DISPLAY_IMAGE_PATH("i1.image"),
        display_test_i1_image,
        sizeof(display_test_i1_image));
    display_test_write_file(
        storage,
        DISPLAY_IMAGE_PATH("argb.image"),
        display_test_argb_image,
        sizeof(display_test_argb_image));
    display_test_write_file(
        storage,
        DISPLAY_IMAGE_PATH("short.image"),
        display_test_i1_image,
        DISPLAY_LVGL_HEADER_SIZE);
    display_test_write_file(
        storage,
        DISPLAY_IMAGE_PATH("bad.png"),
        display_test_not_image,
        strlen(display_test_not_image));
    display_test_write_big_image(storage);

    furi_record_close(RECORD_STORAGE);
}

static void display_test_remove_images(void) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_remove_recursive(storage, DISPLAY_APP_ASSETS_PATH);
    furi_record_close(RECORD_STORAGE);
}

MU_TEST(js_tests_display_images) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    display_test_write_images();

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, condition) { if(!condition) failures.push(name); }"
        "function throws(fn, type) {"
        "    try { fn(); } catch(e) { return e.constructor === type; }"
        "    return false;"
        "}"
        "const png = display.loadImage('images/small.png');"
        "check('png size', png.width === 3 && png.height === 2);"
        "const i1 = display.loadImage('images/i1.image');"
        "check('i1 size', i1.width === 4 && i1.height === 2);"
        "const argb = display.loadImage('images/argb.image');"
        "check('argb size', argb.width === 2 && argb.height === 2);"
        "const stock = display.loadImage('stock:shared/checkmark_front_8x8.image');"
        "check('stock size', stock.width === 8 && stock.height === 8);"
        "check('no path', throws(() => display.loadImage(), TypeError));"
        "check('path type', throws(() => display.loadImage(1), TypeError));"
        "check('empty path', throws(() => display.loadImage(''), TypeError));"
        "check('absolute', throws(() => display.loadImage('/ext/x.png'), TypeError));"
        "check('parent', throws(() => display.loadImage('images/../../x.png'), TypeError));"
        "check('stock empty', throws(() => display.loadImage('stock:shared/'), TypeError));"
        "check('stock folder', throws(() => display.loadImage('stock:checkmark_front_8x8.image'), TypeError));"
        "check('stock other', throws(() => display.loadImage('stock:other/checkmark_front_8x8.image'), TypeError));"
        "check('stock subdir', throws(() => display.loadImage('stock:shared/a/x.image'), TypeError));"
        "check('stock parent', throws(() => display.loadImage('stock:shared/..'), TypeError));"
        "check('missing', throws(() => display.loadImage('images/missing.png'), Error));"
        "check('stock missing', throws(() => display.loadImage('stock:shared/checkmark_front_8x8'), Error));"
        "check('not image', throws(() => display.loadImage('images/bad.png'), Error));"
        "check('truncated', throws(() => display.loadImage('images/short.image'), Error));"
        "const s = display.createSurface('front');"
        "check('draw args', throws(() => s.drawImage(png, 0), TypeError));"
        "check('draw scale', throws(() => s.drawImage(png, 0, 0, 3, 2), TypeError));"
        "check('draw object', throws(() => s.drawImage({}, 0, 0), TypeError));"
        "check('draw surface', throws(() => s.drawImage(s, 0, 0), TypeError));"
        "check('draw nan', throws(() => s.drawImage(png, NaN, 0), TypeError));"
        "check('crop int', throws(() => s.drawImage(png, 0.5, 0, 1, 1, 0, 0, 1, 1), RangeError));"
        "check('crop size', throws(() => s.drawImage(png, 0, 0, -1, 1, 0, 0, -1, 1), RangeError));"
        "check('crop scale', throws(() => s.drawImage(png, 0, 0, 2, 2, 0, 0, 4, 4), RangeError));"
        "s.clear(0x000080);"
        "s.drawImage(png, 0, 0);"
        "s.drawImage(i1, 10.7, -1);"
        "s.drawImage(argb, -1e12, 1e12);"
        "s.drawImage(stock, 64, 8);"
        "s.drawImage(stock, 2, 2, 4, 4, 20, 4, 4, 4);"
        "s.drawImage(stock, -10, -10, 100, 100, 30, 0, 100, 100);"
        "s.drawImage(stock, 0, 0, 0, 0, 0, 0, 0, 0);"
        "s.present();"
        "s.destroy();"
        "check('destroyed', throws(() => s.drawImage(png, 0, 0), Error));"
        "const kept = [display.loadImage('images/big.image'), display.loadImage('images/big.image')];"
        "check('big size', kept[1].width === 120 && kept[1].height === 120);"
        "check('budget', throws(() => display.loadImage('images/big.image'), RangeError));"
        "kept.length = 0;"
        "for(let i = 0; i < 4; ++i) display.loadImage('images/big.image');"
        "console.log(failures.length === 0 ? 'OK' : 'FAIL ' + failures.join());",
        buf,
        DISPLAY_IMAGES_TIMEOUT_MS);

    display_test_remove_images();

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
}

// Loading the "global" font alone takes over a second
#define DISPLAY_TEXT_TIMEOUT_MS (5000)

MU_TEST(js_tests_display_text) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, condition) { if(!condition) failures.push(name); }"
        "function throws(fn, type) {"
        "    try { fn(); } catch(e) { return e.constructor === type; }"
        "    return false;"
        "}"
        "const fonts = ['tiny', 'small', 'normal', 'condensed', 'bold', 'large',"
        "    'extra_large', 'global', 'superscript'];"
        "for(const font of fonts) {"
        "    const m = display.measureText('Ag', font);"
        "    check(font, m.width > 0 && m.baseline > 0 && m.baseline <= m.height &&"
        "        m.inkTop >= 0 && m.inkTop < m.baseline);"
        "}"
        "const empty = display.measureText('', 'small');"
        "const one = display.measureText('A', 'small');"
        "const two = display.measureText('AA', 'small');"
        "check('empty', empty.width === 0 && empty.inkTop === 0 && empty.height === one.height);"
        "check('width adds', one.width > 0 && two.width === 2 * one.width);"
        "check('space', display.measureText(' ', 'small').inkTop === 0);"
        "check('control', display.measureText('A\\nA\\t', 'small').width === two.width);"
        "check('missing glyph', display.measureText('\\u4e00', 'small').width > 0);"
        "check('size limit', display.measureText('A'.repeat(1024), 'small').width === 1024 * one.width);"
        "check('too long', throws(() => display.measureText('A'.repeat(1025), 'small'), RangeError));"
        "check('text type', throws(() => display.measureText(1, 'small'), TypeError));"
        "check('font name', throws(() => display.measureText('A', 'huge'), TypeError));"
        "check('font type', throws(() => display.measureText('A', 7), TypeError));"
        "check('measure args', throws(() => display.measureText('A'), TypeError));"
        "const s = display.createSurface('front');"
        "check('draw args', throws(() => s.drawText('A', 0, 0, 'small'), TypeError));"
        "check('draw text', throws(() => s.drawText(null, 0, 0, 'small', 0), TypeError));"
        "check('draw nan', throws(() => s.drawText('A', NaN, 0, 'small', 0), TypeError));"
        "check('draw font', throws(() => s.drawText('A', 0, 0, 'huge', 0), TypeError));"
        "check('draw color', throws(() => s.drawText('A', 0, 0, 'small', 0x1000000), RangeError));"
        "s.drawText('Hello', 0, 0, 'small', 0xFFFFFF);"
        "s.drawText('Hello \\u4e00', -3.5, -2.5, 'bold', 0x00FF00);"
        "s.drawText('', 0, 0, 'small', 0);"
        "s.drawText('A'.repeat(1024), -1e12, 1e12, 'small', 0xFFFFFF);"
        "s.drawText('A'.repeat(1024), 1e12, -1e12, 'global', 0xFFFFFF);"
        "s.drawText('A'.repeat(1024), -3000, 0, 'global', 0xFFFFFF);"
        "s.present();"
        "s.destroy();"
        "check('destroyed', throws(() => s.drawText('A', 0, 0, 'small', 0), Error));"
        "const back = display.createSurface('back');"
        "back.drawText('Back', 1, 1, 'extra_large', 0x808080);"
        "back.present();"
        "back.destroy();"
        "console.log(failures.length === 0 ? 'OK' : 'FAIL ' + failures.join());",
        buf,
        DISPLAY_TEXT_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
}

#define TIMER_TEST_TIMEOUT_MS (1000)

MU_TEST(js_tests_display_opacity) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, condition) { if(!condition) failures.push(name); }"
        "function throws(fn, type) {"
        "    try { fn(); } catch(e) { return e.constructor === type; }"
        "    return false;"
        "}"
        "const image = display.loadImage('stock:shared/checkmark_front_8x8.image');"
        "const s = display.createSurface('front');"
        "s.clear(0x102040, 0.5);"
        "s.clear(undefined, 0.25);"
        "s.setPixel(1, 1, 0xFFFFFF, 0);"
        "s.fillRect(0, 0, 72, 16, 0xFF0000, 0.5);"
        "s.strokeRect(1, 1, 10, 10, 0x00FF00, 1);"
        "s.drawLine(0, 0, 71, 15, 0x0000FF, undefined);"
        "s.putPixels(0, 0, 2, 1, new Uint32Array([0xFFFFFF, 0x808080]), 0.75);"
        "s.putPixels(0, 0, 2, 1, [0xFFFFFF, 0x808080], 0.75);"
        "s.drawImage(image, 0, 0, 0.5);"
        "s.drawImage(image, 0, 0, 4, 4, 10, 0, 4, 4, 0.5);"
        "s.drawText('Faded', 0, 0, 'small', 0xFFFFFF, 0.3);"
        "s.clip(0, 0, 8, 8).fillRect(0, 0, 72, 16, 0xFFFFFF, 0.5);"
        "check('range high', throws(() => s.fillRect(0, 0, 1, 1, 0, 1.5), RangeError));"
        "check('range low', throws(() => s.fillRect(0, 0, 1, 1, 0, -0.1), RangeError));"
        "check('nan', throws(() => s.setPixel(0, 0, 0, NaN), TypeError));"
        "check('infinity', throws(() => s.setPixel(0, 0, 0, Infinity), TypeError));"
        "check('type', throws(() => s.clear(0, '0.5'), TypeError));"
        "check('null', throws(() => s.drawLine(0, 0, 1, 1, 0, null), TypeError));"
        "check('pixels', throws(() => s.putPixels(0, 0, 1, 1, [0], 2), RangeError));"
        "check('image', throws(() => s.drawImage(image, 0, 0, 2), RangeError));"
        "check('image crop', throws(() => s.drawImage(image, 0, 0, 4, 4, 0, 0, 4, 4, -1), RangeError));"
        "check('image count', throws(() => s.drawImage(image, 0, 0, 4, 4, 0), TypeError));"
        "check('text', throws(() => s.drawText('A', 0, 0, 'small', 0, 7), RangeError));"
        "s.present();"
        "s.destroy();"
        "console.log(failures.length === 0 ? 'OK' : 'FAIL ' + failures.join());",
        buf,
        DISPLAY_JOIN_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
}

MU_TEST(js_tests_display_round_rect) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, condition) { if(!condition) failures.push(name); }"
        "function throws(fn, type) {"
        "    try { fn(); } catch(e) { return e.constructor === type; }"
        "    return false;"
        "}"
        "const s = display.createSurface('back');"
        "const c = s.clip(10, 10, 20, 20);"
        "check('methods', typeof c.fillRoundRect === 'function' && typeof c.strokeRoundRect === 'function');"
        "s.fillRoundRect(0, 0, 148, 80, 8, 0x808080);"
        "s.strokeRoundRect(2.5, 2.5, 30.7, 12.2, 3.5, 0xFFFFFF, 0.5);"
        "s.fillRoundRect(40, 40, -20, -10, 1e300, 0xFFFFFF);"
        "s.fillRoundRect(0, 0, 0, 0, 2, 0xFFFFFF);"
        "s.strokeRoundRect(-1e9, -1e9, 2e9, 2e9, 1e9, 0xFFFFFF);"
        "s.fillRoundRect(1, 1, 5, 5, -0, 0xFFFFFF);"
        "c.strokeRoundRect(0, 0, 148, 80, 20, 0x000000, 1);"
        "check('no radius', throws(() => s.fillRoundRect(0, 0, 10, 10), TypeError));"
        "check('no color', throws(() => s.strokeRoundRect(0, 0, 10, 10, 2), TypeError));"
        "check('radius string', throws(() => s.fillRoundRect(0, 0, 10, 10, '2', 0), TypeError));"
        "check('radius nan', throws(() => s.fillRoundRect(0, 0, 10, 10, NaN, 0), TypeError));"
        "check('radius infinity', throws(() => s.fillRoundRect(0, 0, 10, 10, Infinity, 0), TypeError));"
        "check('radius negative', throws(() => s.strokeRoundRect(0, 0, 10, 10, -0.4, 0), RangeError));"
        "check('color', throws(() => s.fillRoundRect(0, 0, 10, 10, 2, 0x1000000), RangeError));"
        "check('opacity', throws(() => s.fillRoundRect(0, 0, 10, 10, 2, 0, 1.5), RangeError));"
        "s.present();"
        "s.destroy();"
        "check('destroyed', throws(() => c.fillRoundRect(0, 0, 1, 1, 0, 0), Error));"
        "console.log(failures.length === 0 ? 'OK' : 'FAIL ' + failures.join());",
        buf,
        DISPLAY_JOIN_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
}

MU_TEST(js_tests_display_circle) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, condition) { if(!condition) failures.push(name); }"
        "function throws(fn, type) {"
        "    try { fn(); } catch(e) { return e.constructor === type; }"
        "    return false;"
        "}"
        "const s = display.createSurface('front');"
        "const c = s.clip(10, 2, 20, 10);"
        "check('methods', typeof c.fillCircle === 'function' && typeof c.strokeCircle === 'function');"
        "s.fillCircle(36, 8, 7, 0x2060FF);"
        "s.strokeCircle(10.9, 8.2, 3.6, 0xFFFFFF, 0.5);"
        "s.fillCircle(0, 0, 0, 0xFFFFFF);"
        "s.fillCircle(-1e300, 1e300, 1e300, 0xFFFFFF);"
        "s.strokeCircle(1e9, -1e9, 1e300, 0xFFFFFF);"
        "s.fillCircle(5, 5, -0, 0xFFFFFF);"
        "c.strokeCircle(20, 7, 30, 0x000000, 1);"
        "check('no radius', throws(() => s.fillCircle(0, 0), TypeError));"
        "check('no color', throws(() => s.strokeCircle(0, 0, 2), TypeError));"
        "check('center', throws(() => s.fillCircle('1', 0, 2, 0), TypeError));"
        "check('radius nan', throws(() => s.fillCircle(0, 0, NaN, 0), TypeError));"
        "check('radius negative', throws(() => s.strokeCircle(0, 0, -1, 0), RangeError));"
        "check('color', throws(() => s.fillCircle(0, 0, 2, -1), RangeError));"
        "check('opacity', throws(() => s.strokeCircle(0, 0, 2, 0, -0.5), RangeError));"
        "s.present();"
        "s.destroy();"
        "check('destroyed', throws(() => c.strokeCircle(0, 0, 1, 0), Error));"
        "console.log(failures.length === 0 ? 'OK' : 'FAIL ' + failures.join());",
        buf,
        DISPLAY_JOIN_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
}

// 20 chained callbacks took at least 200 ms with the former 10 ms minimum delay
MU_TEST(js_tests_timer_min_delay) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "const failures = [];"
        "function check(name, ok) { if(!ok) failures.push(name); }"
        "function throws(f, type) { try { f(); return false; } catch(e) { return e instanceof type; } }"
        "check('timeout nan', throws(() => setTimeout(() => {}, NaN), TypeError));"
        "check('interval nan', throws(() => setInterval(() => {}, NaN), TypeError));"
        "const TICKS = 20;"
        "const MAX_MS = 100;"
        "let count = 0;"
        "let start = Date.now();"
        "function startInterval() {"
        "  check('timeout delay', Date.now() - start < MAX_MS);"
        "  count = 0;"
        "  start = Date.now();"
        "  const id = setInterval(() => {"
        "    if(++count < TICKS) return;"
        "    clearInterval(id);"
        "    check('interval delay', Date.now() - start < MAX_MS);"
        "    console.log(failures.length === 0 ? 'OK' : 'FAIL ' + failures.join());"
        "  }, 0);"
        "}"
        "function onTimeout() {"
        "  if(++count < TICKS) setTimeout(onTimeout, 0); else startInterval();"
        "}"
        "setTimeout(onTimeout, -5);",
        buf,
        TIMER_TEST_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
}

// Ending the last task and starting another one in the same callback must not finish the script.
// The garbage forces a collection while the callback runs after it has cleared its own timer.
MU_TEST(js_tests_task_replaced_in_callback) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "function run(label, next) {"
        "  let count = 0;"
        "  const id = setInterval(() => {"
        "    if(++count < 3) return;"
        "    clearInterval(id);"
        "    for(let i = 0; i < 500; i++) { const garbage = { text: label + i }; }"
        "    next(label);"
        "  }, 1);"
        "}"
        "run('a', (a) => {"
        "  const s = display.createSurface('front');"
        "  setTimeout(() => {"
        "    s.destroy();"
        "    run(a + 'b', (ab) => setTimeout(() => console.log(ab), 0));"
        "  }, 0);"
        "});",
        buf,
        TIMER_TEST_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("ab\n", buf);
}

// clearInterval(undefined) and other ids that no timer can have must not clear the first timer,
// while an id given as a string still clears its timer
MU_TEST(js_tests_timer_clear_invalid_id) {
    char buf[DISPLAY_CONSOLE_BUFFER_SIZE] = {0};

    const DisplayTestResult result = display_test_run(
        "let fired = false;"
        "const id = setTimeout(() => { fired = true; }, 0);"
        "clearInterval(undefined);"
        "clearInterval();"
        "clearTimeout(0, 1);"
        "clearTimeout(null);"
        "clearTimeout(0);"
        "clearTimeout(-1);"
        "clearTimeout(NaN);"
        "let threw = false;"
        "try { clearTimeout(Symbol()); } catch(e) { threw = e instanceof TypeError; }"
        "const other = setTimeout(() => { fired = false; }, 0);"
        "clearTimeout(String(other));"
        "setTimeout(() => console.log(id > 0 && fired && threw ? 'OK' : 'FAIL'), 5);",
        buf,
        TIMER_TEST_TIMEOUT_MS);

    DISPLAY_TEST_ASSERT_RAN(result);
    mu_assert_int_eq(JsRunnerErrorNone, result.join_error);
    mu_assert_string_eq("OK\n", buf);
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
    MU_RUN_TEST(js_tests_display_clip);
    MU_RUN_TEST(js_tests_display_surface_keeps_app_alive);
    MU_RUN_TEST(js_tests_display_surface_closed_on_exception);
    MU_RUN_TEST(js_tests_display_images);
    MU_RUN_TEST(js_tests_display_text);
    MU_RUN_TEST(js_tests_display_opacity);
    MU_RUN_TEST(js_tests_display_round_rect);
    MU_RUN_TEST(js_tests_display_circle);
    MU_RUN_TEST(js_tests_timer_min_delay);
    MU_RUN_TEST(js_tests_task_replaced_in_callback);
    MU_RUN_TEST(js_tests_timer_clear_invalid_id);
}

int run_minunit_js_test(void) {
    MU_RUN_SUITE(js_test_suite);
    return MU_EXIT_CODE;
}
