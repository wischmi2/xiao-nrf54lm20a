#include <stdio.h>
#include <string.h>

#include "board.h"
#include "button.h"
#include "buzzer.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "oled_ssd1306.h"
#include "rtc_pcf8563.h"
#include "sdcard.h"

static const char *TAG = "bringup";

typedef struct {
    bool i2c_oled;
    bool i2c_rtc;
    bool oled;
    bool rtc;
    bool buzzer;
    bool button;
    bool sd;
} bringup_flags_t;

static i2c_master_bus_handle_t s_i2c_bus;

static esp_err_t i2c_bus_init(void)
{
    i2c_master_bus_config_t cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA_GPIO,
        .scl_io_num = BOARD_I2C_SCL_GPIO,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, &s_i2c_bus);
}

static void i2c_scan_once(bringup_flags_t *flags, int *found_count)
{
    *found_count = 0;
    flags->i2c_oled = false;
    flags->i2c_rtc = false;

    ESP_LOGI(TAG, "I2C scan on SDA=%d SCL=%d", (int)BOARD_I2C_SDA_GPIO, (int)BOARD_I2C_SCL_GPIO);
    for (uint8_t addr = 1; addr < 127; addr++) {
        esp_err_t err = i2c_master_probe(s_i2c_bus, addr, 100);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "  found 0x%02X", addr);
            (*found_count)++;
            if (addr == BOARD_OLED_I2C_ADDR) {
                flags->i2c_oled = true;
            }
            if (addr == BOARD_RTC_I2C_ADDR) {
                flags->i2c_rtc = true;
            }
        }
    }
}

static void i2c_scan(bringup_flags_t *flags)
{
    /* Expansion peripherals need a moment after USB power-up */
    vTaskDelay(pdMS_TO_TICKS(100));

    int found = 0;
    for (int attempt = 1; attempt <= 3; attempt++) {
        i2c_scan_once(flags, &found);
        if (flags->i2c_oled && flags->i2c_rtc) {
            break;
        }
        ESP_LOGW(TAG, "I2C attempt %d: %d device(s), OLED=%d RTC=%d — retrying",
                 attempt, found, flags->i2c_oled, flags->i2c_rtc);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    if (found == 0) {
        ESP_LOGE(TAG, "No I2C devices — seat XIAO on Expansion Base, power switch ON");
    }
}

static const char *passfail(bool ok)
{
    return ok ? "OK" : "FAIL";
}

static void render_status(const bringup_flags_t *f, const rtc_datetime_t *dt, bool btn)
{
    const sdcard_status_t *sd = sdcard_get_status();
    oled_clear();
    oled_draw_text(0, 0, "XIAO Expansion");
    if (dt && rtc_time_valid(dt)) {
        oled_printf(0, 1, "%04d-%02d-%02d", dt->year, dt->month, dt->day);
        oled_printf(0, 2, "%02d:%02d:%02d", dt->hour, dt->minute, dt->second);
    } else {
        oled_draw_text(0, 1, "RTC: ----");
        oled_draw_text(0, 2, "");
    }
    oled_printf(0, 3, "OLED %s RTC %s", passfail(f->oled), passfail(f->rtc));
    oled_printf(0, 4, "BUZ %s BTN %s", passfail(f->buzzer), btn ? "DOWN" : "up");
    oled_printf(0, 5, "%s", sd ? sd->status : "SD: ?");
    oled_printf(0, 6, "I2C 3C:%s 51:%s", passfail(f->i2c_oled), passfail(f->i2c_rtc));
    oled_draw_text(0, 7, "Btn=beep");
    oled_flush();
}

void app_main(void)
{
    bringup_flags_t flags = {0};
    ESP_LOGI(TAG, "XIAO ESP32-C6 Expansion Base bring-up");

    ESP_ERROR_CHECK(i2c_bus_init());
    i2c_scan(&flags);

    if (flags.i2c_oled) {
        flags.oled = (oled_init(s_i2c_bus) == ESP_OK);
    } else {
        ESP_LOGE(TAG, "OLED (0x3C) not found on I2C");
    }

    if (flags.i2c_rtc) {
        flags.rtc = (rtc_init(s_i2c_bus) == ESP_OK);
    } else {
        ESP_LOGE(TAG, "RTC (0x51) not found on I2C");
    }

    flags.buzzer = (buzzer_init() == ESP_OK);
    flags.button = (button_init() == ESP_OK);

    sdcard_status_t sd = {0};
    flags.sd = (sdcard_init(&sd) == ESP_OK);

    if (flags.oled) {
        oled_clear();
        oled_draw_text(0, 0, "Bring-up...");
        oled_printf(0, 2, "OLED %s", passfail(flags.oled));
        oled_printf(0, 3, "RTC  %s", passfail(flags.rtc));
        oled_printf(0, 4, "BUZ  %s", passfail(flags.buzzer));
        oled_printf(0, 5, "SD   %s", sd.status);
        oled_flush();
    }

    if (flags.buzzer) {
        buzzer_beep(1000, 120);
        vTaskDelay(pdMS_TO_TICKS(80));
        buzzer_beep(1500, 120);
    }

    ESP_LOGI(TAG, "Self-test: OLED=%d RTC=%d BUZ=%d SD=%d I2C[3C=%d 51=%d]",
             flags.oled, flags.rtc, flags.buzzer, flags.sd,
             flags.i2c_oled, flags.i2c_rtc);

    while (true) {
        rtc_datetime_t dt = {0};
        if (flags.rtc) {
            rtc_get_time(&dt);
        }

        bool pressed = flags.button && button_pressed();
        if (flags.button && button_was_pressed() && flags.buzzer) {
            buzzer_beep(2000, 80);
        }

        if (flags.oled) {
            render_status(&flags, flags.rtc ? &dt : NULL, pressed);
        } else if (flags.rtc) {
            static int log_div;
            if ((log_div++ % 5) == 0) {
                ESP_LOGI(TAG, "%04d-%02d-%02d %02d:%02d:%02d btn=%d",
                         dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second, pressed);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
