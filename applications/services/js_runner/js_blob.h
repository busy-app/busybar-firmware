#pragma once

#include "js_runner_i.h"

#define JS_BLOB_CLASS_NAME "Blob"

void js_setup_blob(void);

SizedBufferConst js_blob_get_buffer(jerry_value_t blob);

const FuriString* js_blob_get_mime(jerry_value_t blob);
