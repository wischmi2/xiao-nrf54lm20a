#pragma once

#include "esp_err.h"

esp_err_t buzzer_init(void);
/** Play a tone at freq_hz for duration_ms (blocking). */
esp_err_t buzzer_beep(uint32_t freq_hz, uint32_t duration_ms);
void buzzer_off(void);
