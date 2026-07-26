#pragma once

#include <stdbool.h>

#include "esp_err.h"

typedef struct {
    bool mounted;
    bool smoke_ok;
    char status[24]; /* short OLED line */
} sdcard_status_t;

esp_err_t sdcard_init(sdcard_status_t *out);
const sdcard_status_t *sdcard_get_status(void);
