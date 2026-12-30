#include "js_fetch.h"
#include "js_readable_stream.h"
#include "js_fetch_body_methods.h"
#include "js_fetch_request.h"
#include "js_headers.h"
#include "js_request.h"
#include "js_response.h"

#include <fetch/fetch.h>
#include <http/http_response.h>

#define TAG "JsFetch"

#define IS_RUNNING(child) (instance->child.status == ChildStatusRunning)

static void enqueue_fetch_event_data(
    JsFetch* instance,
    JsFetchEventType type,
    const void* data,
    size_t data_size) {
    char* buf = malloc(data_size);
    memcpy(buf, data, data_size);
    JsFetchEvent msg = {
        .type = type,
        .instance = instance,
        .data =
            {
                .buffer = buf,
                .size = data_size,
            },
    };
    furi_message_queue_put(instance->event_queue, &msg, FuriWaitForever);
}

static void enqueue_fetch_event_error(JsFetch* instance, const char* error) {
    JsFetchEvent msg = {
        .type = JsFetchEventTypeError,
        .instance = instance,
        .error = furi_string_alloc_set(error)};
    furi_message_queue_put(instance->event_queue, &msg, FuriWaitForever);
}

static void enqueue_fetch_event(JsFetch* instance, JsFetchEventType type) {
    JsFetchEvent msg = {
        .type = type,
        .instance = instance,
    };
    furi_message_queue_put(instance->event_queue, &msg, FuriWaitForever);
}

static void fetch_headers_callback(const void* data, size_t data_size, void* ctx) {
    JsFetch* context = ctx;
    enqueue_fetch_event_data(context, JsFetchEventTypeHeaders, data, data_size);
}

static void fetch_error_callback(const char* error, void* ctx) {
    JsFetch* context = ctx;
    enqueue_fetch_event_error(context, error);
}

static void fetch_rx_data_callback(const void* data, size_t data_size, void* ctx) {
    JsFetch* context = ctx;
    if(data_size > 0) {
        enqueue_fetch_event_data(context, JsFetchEventTypeRxData, data, data_size);
    }
}

static void fetch_done_callback(FetchHandle* handle, FetchStatus status, void* ctx) {
    UNUSED(handle);
    UNUSED(status);
    JsFetch* context = ctx;

    enqueue_fetch_event(context, JsFetchEventTypeFetchDone);
}

static void empty_event_queue(JsFetch* instance) {
    while(!DataEventQueue_empty_p(instance->chunk_queue)) {
        JsFetchDataEvent event;
        DataEventQueue_pop_front(&event, instance->chunk_queue);
        switch(event.type) {
        case JsFetchDataEventTypeData:
            free(event.data.buffer);
            break;
        case JsFetchDataEventTypeError:
            furi_string_free(event.error);
            break;
        case JsFetchDataEventTypeDone:
            break;
        case JsFetchDataEventTypeInvalid:
            furi_check(false);
            break;
        }
    }
}

static bool free_if_not_running(JsFetch* instance) {
    if(!IS_RUNNING(sink) && !IS_RUNNING(fetch) && !IS_RUNNING(response) && !IS_RUNNING(promise) &&
       !instance->sink.feeding) {
        JS_TRACE("free %p", instance);
        empty_event_queue(instance);
        DataEventQueue_clear(instance->chunk_queue);
        js_fetch_request_clear(&instance->request);
        free(instance);

        return true;
    } else {
        return false;
    }
}
static void feed_data_sink(JsFetch* instance);

static void promise_free_cb(void* native_p, jerry_object_native_info_t* info_p) {
    UNUSED(info_p);
    JS_TRACE("promise free");
    JsFetch* instance = native_p;
    instance->promise.status = ChildStatusDone;
    free_if_not_running(instance);
}

static void response_free_cb(void* native_p, jerry_object_native_info_t* info_p) {
    UNUSED(info_p);
    JS_TRACE("response free");
    JsFetch* instance = native_p;
    instance->response.status = ChildStatusDone;
    free_if_not_running(instance);
}

static const jerry_object_native_info_t promise_native_info = {.free_cb = promise_free_cb};
const jerry_object_native_info_t js_fetch_response_native_info = {.free_cb = response_free_cb};

static jerry_value_t fetch(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(call_info);
    UNUSED(args);

    if(args_count == 0) {
        return js_rejected_promise("At least 1 argument required, but only 0 passed");
    }
    jerry_value_t url = JS_ARG(0);
    jerry_value_t init = JS_ARG_OR_UNDEFINED(1);

    jerry_value_t request = js_request_construct(url, init);
    if(jerry_value_is_exception(request)) {
        return js_rejected_promise_from_exception(request);
    }

    FetchRequest fetch_request = {0};
    const jerry_value_t parse_result = js_fetch_request_parse(request, &fetch_request);
    jerry_value_free(request);

    if(jerry_value_is_exception(parse_result)) {
        return js_rejected_promise_from_exception(parse_result);
    }

    JS_TRACE("Fetch %s", fetch_request.url);

    JsFetch* instance = malloc(sizeof(JsFetch));
    instance->request = fetch_request;

    instance->promise.promise = jerry_promise();
    instance->promise.status = ChildStatusRunning;
    instance->response.status = ChildStatusNotYet;
    instance->fetch.status = ChildStatusRunning;
    instance->sink.status = ChildStatusNotYet;

    jerry_object_set_native_ptr(instance->promise.promise, &promise_native_info, instance);

    DataEventQueue_init(instance->chunk_queue);

    Fetch* fetch = NULL;
    WITH_JS_RUNNER_APP(app, {
        instance->app = app;
        instance->request.tls_session_scope = furi_string_get_cstr(app->app_id);
        instance->event_queue = app->fetch.event_queue;
        fetch = js_runner_get_fetch(app);
    });

    FetchCallbacks callbacks = {
        .callback_context = instance,
        .header_callback = fetch_headers_callback,
        .error_callback = fetch_error_callback,
        .rx_data_callback = fetch_rx_data_callback,
        .done_callback = fetch_done_callback,
    };
    instance->fetch.handle = fetch_init(fetch, &instance->request, &callbacks);
    if(!instance->fetch.handle) {
        JS_TRACE("out of resources %p", instance);
        instance->fetch.status = ChildStatusDone;
        jerry_value_free(instance->promise.promise);
        return js_rejected_promise("out of resources");
    } else {
        fetch_start(instance->fetch.handle);
        WITH_JS_RUNNER_APP(app, { js_runner_add_fetch_op(app, instance); });
        return jerry_value_copy(instance->promise.promise);
    }
}

static jerry_value_t body_used_getter(
    const jerry_call_info_t* call_info,
    const jerry_value_t args[],
    const jerry_length_t args_count) {
    UNUSED(args);
    UNUSED(args_count);

    JS_TRACE("get bodyUsed");

    JsFetch* instance =
        jerry_object_get_native_ptr(call_info->this_value, &js_fetch_response_native_info);
    JS_CHECK_INSTANCE();

    bool used = instance->sink.status != ChildStatusNotYet;
    return jerry_boolean(used);
}

static jerry_value_t create_response(JsFetch* instance, SizedBuffer headers) {
    HttpResponse http_response;
    http_response_init(&http_response);

    if(!http_response_parse(&http_response, headers.buffer, headers.size)) {
        // Log error, but continue with blank HTTP response
        FURI_LOG_E(TAG, "Failed to parse response");
    }

    jerry_value_t headers_val = js_headers_alloc(http_response.headers);
    if(jerry_value_is_exception(headers_val)) {
        return headers_val;
    }

    jerry_value_t response = js_response_alloc(http_response.status, http_response.status_text);
    jerry_object_set_native_ptr(response, &js_fetch_response_native_info, instance);

    jerry_value_t readable_stream = js_readable_stream_alloc(instance);
    furi_assert(!jerry_value_is_exception(readable_stream));

    js_set_property(response, "headers", headers_val);
    js_set_property(response, "body", readable_stream);
    js_set_property_getset(response, "bodyUsed", body_used_getter, NULL);
    js_set_property(response, "type", jerry_string_sz("basic"));
    js_set_property(response, "url", jerry_string_sz(instance->request.url));

    js_set_method(response, "arrayBuffer", js_fetch_array_buffer);
    js_set_method(response, "blob", js_fetch_blob);
    js_set_method(response, "bytes", js_fetch_bytes);
    js_set_method(response, "formData", js_fetch_form_data);
    js_set_method(response, "json", js_fetch_json);
    js_set_method(response, "text", js_fetch_text);

    return response;
}

static void process_headers(JsFetch* instance, SizedBuffer data) {
    JS_TRACE("headers");
    if(instance->promise.status != ChildStatusDone) {
        jerry_value_t promise = instance->promise.promise;

        furi_check(jerry_object_delete_native_ptr(promise, &promise_native_info));
        instance->promise.status = ChildStatusDone;

        jerry_value_t response = create_response(instance, data);
        if(!jerry_value_is_exception(response)) {
            instance->response.status = ChildStatusRunning;
            furi_check(jerry_value_is_promise(promise));
            js_check_and_free(jerry_promise_resolve(promise, response));
            jerry_value_free(response);
        } else {
            instance->response.status = ChildStatusDone;
            instance->sink.status = ChildStatusDone;
            fetch_stop(instance->fetch.handle);
            jerry_value_t error = jerry_exception_value(response, true);
            js_check_and_free(jerry_promise_reject(promise, error));
            jerry_value_free(error);
        }
        jerry_value_free(promise);
    } else {
        FURI_LOG_E(TAG, "Unexpected headers");
    }
    free(data.buffer);
    free_if_not_running(instance);
}

static void process_error(JsFetch* instance, FuriString* msg) {
    bool free_msg = true;
    JS_TRACE("error %s", furi_string_get_cstr(msg));
    if(instance->promise.status == ChildStatusRunning) {
        jerry_value_t promise = instance->promise.promise;
        furi_check(jerry_object_delete_native_ptr(promise, &promise_native_info));

        jerry_value_t error = jerry_error_sz(JERRY_ERROR_TYPE, furi_string_get_cstr(msg));
        jerry_value_free(jerry_promise_reject(promise, error));
        jerry_value_free(error);
        jerry_value_free(promise);
        instance->promise.status = ChildStatusDone;
        instance->response.status = ChildStatusDone;
    }
    if(instance->response.status == ChildStatusRunning ||
       instance->sink.status == ChildStatusRunning) {
        JS_TRACE(
            "Error while R:%d S:%d: %s",
            instance->response.status,
            instance->sink.status,
            furi_string_get_cstr(msg));
        DataEventQueue_push_back(
            instance->chunk_queue,
            (JsFetchDataEvent){
                .type = JsFetchDataEventTypeError,
                .error = msg,
            });
        free_msg = false;
        if(instance->sink.status == ChildStatusRunning) {
            feed_data_sink(instance);
        }
    }
    if(free_msg) {
        furi_string_free(msg);
    }
    free_if_not_running(instance);
}

static void feed_data_sink(JsFetch* instance) {
    if(instance->sink.on_event) {
        instance->sink.feeding = true;
        while(!DataEventQueue_empty_p(instance->chunk_queue) &&
              instance->sink.status == ChildStatusRunning) {
            JsFetchDataEvent event;
            DataEventQueue_pop_front(&event, instance->chunk_queue);
            // During this call sink can be deregistered, js objects can be destroyed, but no events can come from the queue
            bool consumed = instance->sink.on_event(instance, &event, instance->sink.context);
            if(!consumed) {
                DataEventQueue_push_front(instance->chunk_queue, event);
                break;
            }
        }
        instance->sink.feeding = false;
        free_if_not_running(instance);
    }
}

static void process_rx_data(JsFetch* instance, SizedBuffer data) {
    JS_TRACE("rx_data");
    if(instance->promise.status != ChildStatusDone ||
       instance->response.status != ChildStatusDone || instance->sink.status != ChildStatusDone) {
        DataEventQueue_push_back(
            instance->chunk_queue,
            (JsFetchDataEvent){.type = JsFetchDataEventTypeData, .data = data});
    } else {
        free(data.buffer);
    }
    if(instance->sink.status == ChildStatusRunning) {
        feed_data_sink(instance);
    }
}

static void process_fetch_done(JsFetch* instance) {
    JS_TRACE("fetch done %p", instance);
    FetchStatus status = fetch_join(instance->fetch.handle, FuriWaitForever);
    instance->fetch.handle = NULL;
    if(status == FetchStatusOk) {
        if(instance->promise.status == ChildStatusRunning) {
            // Done before headers
            process_error(instance, furi_string_alloc_set("Connection closed unexpectedly"));
        } else {
            if(instance->response.status != ChildStatusDone ||
               instance->sink.status != ChildStatusDone) {
                DataEventQueue_push_back(
                    instance->chunk_queue,
                    (JsFetchDataEvent){
                        .type = JsFetchDataEventTypeDone,
                    });
            }
            if(instance->sink.status == ChildStatusRunning) {
                feed_data_sink(instance);
            }
        }
    } else {
        // aborted
    }

    JsRunnerApp* app = instance->app;
    js_runner_del_fetch_op(app, instance);

    instance->fetch.status = ChildStatusDone;
    if(instance->promise.status == ChildStatusRunning) {
        // Fetch completed before headers
        process_error(instance, furi_string_alloc_set("Connection closed unexpectedly"));
        return;
    }

    free_if_not_running(instance);
}

void js_fetch_process_event(const JsFetchEvent* event) {
    JsFetch* instance = event->instance;
    switch(event->type) {
    case JsFetchEventTypeHeaders:
        process_headers(instance, event->data);
        break;
    case JsFetchEventTypeRxData:
        process_rx_data(instance, event->data);
        break;
    case JsFetchEventTypeError:
        process_error(instance, event->error);
        break;
    case JsFetchEventTypeFetchDone:
        process_fetch_done(instance);
        break;
    case JsFetchEventTypeInvalid:
        furi_check(false);
        break;
    }
}

bool js_fetch_set_data_sink(
    JsFetch* instance,
    JsFetchDataSinkCallback callback,
    void* callback_context) {
    if(instance->sink.status == ChildStatusNotYet && callback) {
        JS_TRACE("new data sink");
        instance->sink.on_event = callback;
        instance->sink.context = callback_context;
        instance->sink.feeding = false;
        instance->sink.status = ChildStatusRunning;
        feed_data_sink(instance);
        return true;
    } else if(instance->sink.status == ChildStatusRunning && !callback) {
        // Data sink expired and won't accept any more packets
        JS_TRACE("data sink expired");
        instance->sink.on_event = NULL;
        instance->sink.context = NULL;
        instance->sink.status = ChildStatusDone;
        free_if_not_running(instance);
        return true;
    } else if(instance->sink.status == ChildStatusNotYet && !callback) {
        JS_TRACE("no interest in data");
        instance->sink.status = ChildStatusDone;
        free_if_not_running(instance);
        return true;
    }
    return false;
}

void js_fetch_data_sink_ready(JsFetch* instance) {
    if(!instance->sink.feeding) {
        feed_data_sink(instance);
    }
}

bool js_fetch_cancel(JsFetch* instance) {
    if(instance->sink.status == ChildStatusRunning) {
        return false;
    }
    instance->sink.status = ChildStatusDone;
    if(instance->fetch.status == ChildStatusRunning && instance->fetch.handle) {
        fetch_stop(instance->fetch.handle);
    }
    free_if_not_running(instance);
    return true;
}

void js_fetch_abort(JsFetch* instance) {
    JS_TRACE("Abort fetch %p", instance);
    if(instance->fetch.status == ChildStatusRunning && instance->fetch.handle) {
        fetch_stop(instance->fetch.handle);
    }
}

void js_setup_fetch(void) {
    jerry_value_t global_obj = jerry_current_realm();
    js_set_method(global_obj, "fetch", fetch);
    jerry_value_free(global_obj);
}
