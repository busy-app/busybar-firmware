#pragma once

#include "js_runner_i.h"
#include <http/http_form_data.h>

#define JS_FORM_DATA_CLASS_NAME "FormData"

void js_setup_form_data(void);

HttpFormData* js_form_data_get_inner(jerry_value_t form_data);
