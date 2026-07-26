#pragma once

#include "driver/gpio.h"
#include "driver/i2c_types.h"
#include "driver/spi_master.h"
#include "hal/i2c_types.h"

/* Seeed XIAO ESP32-C6 + Expansion Base for XIAO */

/* I2C (OLED SSD1306 @ 0x3C, RTC PCF8563 @ 0x51) */
#define BOARD_I2C_PORT          I2C_NUM_0
#define BOARD_I2C_SDA_GPIO      GPIO_NUM_22  /* D4 */
#define BOARD_I2C_SCL_GPIO      GPIO_NUM_23  /* D5 */
#define BOARD_I2C_FREQ_HZ       400000

#define BOARD_OLED_I2C_ADDR     0x3C
#define BOARD_RTC_I2C_ADDR      0x51

#define BOARD_OLED_WIDTH        128
#define BOARD_OLED_HEIGHT       64

/* Passive buzzer on D3 */
#define BOARD_BUZZER_GPIO       GPIO_NUM_21  /* D3 */

/* User button on D1 (active low, external/internal pull-up) */
#define BOARD_BUTTON_GPIO       GPIO_NUM_1   /* D1 */

/* SD card via SPI (CS on D2) */
#define BOARD_SD_SPI_HOST       SPI2_HOST
#define BOARD_SD_MOSI_GPIO      GPIO_NUM_18  /* D10 */
#define BOARD_SD_MISO_GPIO      GPIO_NUM_20  /* D9 */
#define BOARD_SD_SCLK_GPIO      GPIO_NUM_19  /* D8 */
#define BOARD_SD_CS_GPIO        GPIO_NUM_2   /* D2 */

#define BOARD_SD_MOUNT_POINT    "/sdcard"
