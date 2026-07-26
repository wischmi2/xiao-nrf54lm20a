idf_component_register(
    SRCS
        "app_main.c"
        "oled_ssd1306.c"
        "rtc_pcf8563.c"
        "buzzer.c"
        "button.c"
        "sdcard.c"
    INCLUDE_DIRS "."
    REQUIRES
        driver
        esp_lcd
        esp_timer
        fatfs
        sdmmc
)
