#pragma once
#include "../web_server_i.h"

#include <js_app/js_app_common.h>

#define API_VERSION {30, 0, 0}

#define APP_NAME_MAX_LENGTH 63

static_assert(APP_NAME_MAX_LENGTH >= JS_APP_ID_LEN_MAX);

// Access logging (also used by web_server.c for static-file requests)
int http_api_extract_status(const struct mg_connection* conn);
void http_api_log_access(struct mg_connection* conn, struct mg_http_message* msg, int status_code);

// Check for JS applications accessing the API
bool http_api_is_request_from_js(const struct mg_connection* conn);

// Resolve a request file path (JS applications: /ext/data/ maps to the app data directory)
bool http_api_resolve_asset_path(
    FuriString* fs_path,
    bool is_js_request,
    const char* app_name,
    const char* path);

// Root API handlers
void* http_api_root_alloc(void);
void http_api_root_free(void* ctx);
bool http_api_root_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);
bool http_api_root_hdr_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Assets
void* http_api_assets_alloc(void);
void http_api_assets_free(void* ctx);
bool http_api_assets_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);
bool http_api_assets_hdr_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Storage
void* http_api_storage_alloc(void);
void http_api_storage_free(void* ctx);
bool http_api_storage_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);
bool http_api_storage_hdr_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Display
void* http_api_display_alloc(void);
void http_api_display_free(void* ctx);
bool http_api_display_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Audio
void* http_api_audio_alloc(void);
void http_api_audio_free(void* ctx);
bool http_api_audio_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Input
bool http_api_input_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Status
bool http_api_status_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);
void* http_api_status_alloc(void);
void http_api_status_free(void* ctx);

// Status streaming
void* http_api_status_ws_alloc(void);
void http_api_status_ws_free(void* ctx);
bool http_api_status_ws_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Wifi
void* http_api_wifi_alloc(void);
void http_api_wifi_free(void* ctx);
bool http_api_wifi_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Update API
void* http_api_update_alloc(void);
void http_api_update_free(void* ctx);
bool http_api_update_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);
bool http_api_update_hdr_callback_root(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Streaming
bool http_api_streaming_single_frame_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Ble
void* http_api_ble_alloc(void);
void http_api_ble_free(void* ctx);
bool http_api_ble_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Time
void* http_api_time_alloc(void);
void http_api_time_free(void* ctx);
bool http_api_time_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Name
bool http_api_name_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Log Dump
bool http_api_log_dump_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// MQTT Account
void* http_api_account_alloc(void);
void http_api_account_free(void* ctx);
bool http_api_account_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Busy
void* http_api_busy_alloc(void);
void http_api_busy_free(void* ctx);
bool http_api_busy_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Matter
void* http_api_smart_home_alloc(void);
void http_api_smart_home_free(void* ctx);
bool http_api_smart_home_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Apps
void* http_api_apps_alloc(void);
void http_api_apps_free(void* ctx);
bool http_api_apps_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);
bool http_api_apps_hdr_callback_root(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);

// Power
void* http_api_power_alloc(void);
void http_api_power_free(void* ctx);
bool http_api_power_callback(
    FuriString* path,
    HttpMethod method,
    struct mg_connection* conn,
    struct mg_http_message* msg,
    void* ctx);
