#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"

esp_err_t oled_init(i2c_master_bus_handle_t bus);
void oled_clear(void);
void oled_flush(void);
/** Draw null-terminated ASCII string at character cell (col 0-20, row 0-7). */
void oled_draw_text(int col, int row, const char *text);
void oled_printf(int col, int row, const char *fmt, ...);
