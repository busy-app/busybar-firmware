#pragma once

#include "js_runner_i.h"

void js_setup_display(void);

void js_runner_app_display_init(JsRunnerAppDisplay* instance);
void js_runner_app_display_abort(JsRunnerAppDisplay* instance);
void js_runner_app_display_deinit(JsRunnerAppDisplay* instance);

bool js_runner_app_display_has_surfaces(const JsRunnerAppDisplay* instance);
