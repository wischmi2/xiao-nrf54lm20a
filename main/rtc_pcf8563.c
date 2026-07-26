#include "rtc_pcf8563.h"

#include <string.h>

#include "board.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "rtc";

#define PCF8563_REG_CTRL1   0x00
#define PCF8563_REG_CTRL2   0x01
#define PCF8563_REG_SECONDS 0x02
#define PCF8563_REG_MINUTES 0x03
#define PCF8563_REG_HOURS   0x04
#define PCF8563_REG_DAYS    0x05
#define PCF8563_REG_WEEKDAYS 0x06
#define PCF8563_REG_MONTHS  0x07
#define PCF8563_REG_YEARS   0x08

#define PCF8563_VL_BIT      0x80

static i2c_master_dev_handle_t s_dev;
static bool s_vl;
static bool s_vl_warned;

static uint8_t bcd_to_bin(uint8_t v)
{
    return (uint8_t)(((v >> 4) * 10) + (v & 0x0F));
}

static uint8_t bin_to_bcd(uint8_t v)
{
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

static esp_err_t rtc_write_regs(uint8_t reg, const uint8_t *data, size_t len)
{
    uint8_t buf[16];
    if (len + 1 > sizeof(buf)) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = reg;
    memcpy(&buf[1], data, len);
    return i2c_master_transmit(s_dev, buf, len + 1, 100);
}

static esp_err_t rtc_read_regs(uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, data, len, 100);
}

esp_err_t rtc_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_RTC_I2C_ADDR,
        .scl_speed_hz = BOARD_I2C_FREQ_HZ,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &dev_cfg, &s_dev), TAG, "add device");

    /* Clear STOP / ensure oscillator running */
    uint8_t ctrl1 = 0x00;
    ESP_RETURN_ON_ERROR(rtc_write_regs(PCF8563_REG_CTRL1, &ctrl1, 1), TAG, "ctrl1");

    rtc_datetime_t now = {0};
    esp_err_t err = rtc_get_time(&now);
    /* VL means battery was missing/low — treat clock as unset and reload default */
    if (err != ESP_OK || !rtc_time_valid(&now) || s_vl) {
        ESP_LOGW(TAG, "RTC invalid/unset/VL; loading default 2026-07-24 20:00:00");
        rtc_datetime_t def = {
            .year = 2026,
            .month = 7,
            .day = 24,
            .hour = 20,
            .minute = 0,
            .second = 0,
        };
        ESP_RETURN_ON_ERROR(rtc_set_time(&def), TAG, "set default");
        s_vl = false;
        s_vl_warned = false;
    }

    ESP_LOGI(TAG, "PCF8563 ready");
    return ESP_OK;
}

bool rtc_voltage_low(void)
{
    return s_vl;
}

bool rtc_time_valid(const rtc_datetime_t *t)
{
    if (!t) {
        return false;
    }
    if (t->year < 2000 || t->year > 2099) {
        return false;
    }
    if (t->month < 1 || t->month > 12) {
        return false;
    }
    if (t->day < 1 || t->day > 31) {
        return false;
    }
    if (t->hour > 23 || t->minute > 59 || t->second > 59) {
        return false;
    }
    return true;
}

esp_err_t rtc_get_time(rtc_datetime_t *out)
{
    if (!out || !s_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t raw[7];
    ESP_RETURN_ON_ERROR(rtc_read_regs(PCF8563_REG_SECONDS, raw, sizeof(raw)), TAG, "read");

    s_vl = (raw[0] & PCF8563_VL_BIT) != 0;
    if (s_vl && !s_vl_warned) {
        ESP_LOGW(TAG, "voltage-low flag set (insert CR1220 / clock unreliable)");
        s_vl_warned = true;
    }

    out->second = bcd_to_bin(raw[0] & 0x7F);
    out->minute = bcd_to_bin(raw[1] & 0x7F);
    out->hour = bcd_to_bin(raw[2] & 0x3F);
    out->day = bcd_to_bin(raw[3] & 0x3F);
    /* raw[4] = weekday */
    out->month = bcd_to_bin(raw[5] & 0x1F);
    out->year = 2000 + bcd_to_bin(raw[6]);
    return ESP_OK;
}

esp_err_t rtc_set_time(const rtc_datetime_t *in)
{
    if (!in || !s_dev || !rtc_time_valid(in)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t raw[7];
    raw[0] = bin_to_bcd((uint8_t)in->second); /* clears VL */
    raw[1] = bin_to_bcd((uint8_t)in->minute);
    raw[2] = bin_to_bcd((uint8_t)in->hour);
    raw[3] = bin_to_bcd((uint8_t)in->day);
    raw[4] = 0; /* weekday unused */
    raw[5] = bin_to_bcd((uint8_t)in->month);
    raw[6] = bin_to_bcd((uint8_t)(in->year - 2000));
    return rtc_write_regs(PCF8563_REG_SECONDS, raw, sizeof(raw));
}
