#include "button.h"

#include "board.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "button";

#define DEBOUNCE_US 30000

static bool s_stable_pressed;
static bool s_raw_pressed;
static bool s_edge;
static int64_t s_last_change_us;

esp_err_t button_init(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BOARD_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "gpio");
    s_stable_pressed = false;
    s_raw_pressed = false;
    s_edge = false;
    s_last_change_us = esp_timer_get_time();
    ESP_LOGI(TAG, "button on GPIO%d (active low)", (int)BOARD_BUTTON_GPIO);
    return ESP_OK;
}

bool button_pressed(void)
{
    return s_stable_pressed;
}

bool button_was_pressed(void)
{
    bool raw = gpio_get_level(BOARD_BUTTON_GPIO) == 0;
    int64_t now = esp_timer_get_time();

    if (raw != s_raw_pressed) {
        s_raw_pressed = raw;
        s_last_change_us = now;
    } else if ((now - s_last_change_us) >= DEBOUNCE_US && raw != s_stable_pressed) {
        s_stable_pressed = raw;
        if (raw) {
            s_edge = true;
        }
    }

    if (s_edge) {
        s_edge = false;
        return true;
    }
    return false;
}
