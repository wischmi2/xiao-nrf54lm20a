#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

typedef struct {
    int year;   /* full year, e.g. 2026 */
    int month;  /* 1-12 */
    int day;    /* 1-31 */
    int hour;   /* 0-23 */
    int minute; /* 0-59 */
    int second; /* 0-59 */
} rtc_datetime_t;

esp_err_t rtc_init(i2c_master_bus_handle_t bus);
esp_err_t rtc_get_time(rtc_datetime_t *out);
esp_err_t rtc_set_time(const rtc_datetime_t *in);
bool rtc_time_valid(const rtc_datetime_t *t);
/** True if last successful rtc_get_time saw the PCF8563 voltage-low flag. */
bool rtc_voltage_low(void);
