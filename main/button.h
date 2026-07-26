#pragma once

#include <stdbool.h>

#include "esp_err.h"

esp_err_t button_init(void);
/** True while button is held (active low). */
bool button_pressed(void);
/** Edge detect: true once per press after debounce. */
bool button_was_pressed(void);
