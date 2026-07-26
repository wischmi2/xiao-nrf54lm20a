#include "buzzer.h"

#include "board.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "buzzer";

#define BUZZER_TIMER        LEDC_TIMER_0
#define BUZZER_MODE         LEDC_LOW_SPEED_MODE
#define BUZZER_CHANNEL      LEDC_CHANNEL_0
#define BUZZER_DUTY_RES     LEDC_TIMER_10_BIT
#define BUZZER_DUTY_ON      (512) /* ~50% of 10-bit */

esp_err_t buzzer_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = BUZZER_MODE,
        .duty_resolution = BUZZER_DUTY_RES,
        .timer_num = BUZZER_TIMER,
        .freq_hz = 1000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "timer");

    ledc_channel_config_t channel = {
        .gpio_num = BOARD_BUZZER_GPIO,
        .speed_mode = BUZZER_MODE,
        .channel = BUZZER_CHANNEL,
        .timer_sel = BUZZER_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "channel");
    ESP_LOGI(TAG, "buzzer on GPIO%d", (int)BOARD_BUZZER_GPIO);
    return ESP_OK;
}

void buzzer_off(void)
{
    ledc_set_duty(BUZZER_MODE, BUZZER_CHANNEL, 0);
    ledc_update_duty(BUZZER_MODE, BUZZER_CHANNEL);
}

esp_err_t buzzer_beep(uint32_t freq_hz, uint32_t duration_ms)
{
    if (freq_hz < 100) {
        freq_hz = 100;
    }
    if (freq_hz > 8000) {
        freq_hz = 8000;
    }
    ESP_RETURN_ON_ERROR(ledc_set_freq(BUZZER_MODE, BUZZER_TIMER, freq_hz), TAG, "freq");
    ESP_RETURN_ON_ERROR(ledc_set_duty(BUZZER_MODE, BUZZER_CHANNEL, BUZZER_DUTY_ON), TAG, "duty");
    ESP_RETURN_ON_ERROR(ledc_update_duty(BUZZER_MODE, BUZZER_CHANNEL), TAG, "update");
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
    buzzer_off();
    return ESP_OK;
}
