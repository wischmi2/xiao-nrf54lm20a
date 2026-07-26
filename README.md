# XIAO Expansion Base Bring-up (ESP-IDF)

ESP-IDF firmware for **Seeed XIAO ESP32-C6** seated on the **Expansion Base for XIAO**. Exercises the onboard peripherals:

- 0.96" OLED (SSD1306 @ `0x3C`)
- RTC (PCF8563 @ `0x51`)
- Passive buzzer (D3)
- User button (D1)
- MicroSD (SPI, CS on D2)

Pin / behavior reference also lives in the Zephyr examples under [wischmi2/xiao-nrf54lm20a](https://github.com/wischmi2/xiao-nrf54lm20a) (`platform-seeedboards/examples/zephyr-expansion-base-for-xiao`); this project is ESP-IDF only.

## Hardware pin map

| Peripheral | Interface | XIAO pin | ESP32-C6 GPIO |
|---|---|---|---|
| OLED SSD1306 128x64 (`0x3C`) | I2C | D4 SDA / D5 SCL | GPIO22 / GPIO23 |
| RTC PCF8563 (`0x51`) | I2C | D4 / D5 | GPIO22 / GPIO23 |
| Passive buzzer | PWM (LEDC) | D3 | GPIO21 |
| User button | GPIO (pull-up, active low) | D1 | GPIO1 |
| SD card CS | SPI | D2 | GPIO2 |
| SD SPI | SPI | D8 / D9 / D10 | GPIO19 / GPIO20 / GPIO18 |

## Requirements

- ESP-IDF **5.4.x** (tested against `C:\Users\Brian\esp\esp-idf`)
- XIAO ESP32-C6 plugged into the Expansion Base
- Optional: FAT-formatted microSD for the SD smoke test
- Optional: CR1220 in the RTC holder so time survives power loss

## Build / flash / monitor

In PowerShell:

```powershell
cd C:\Users\Brian\xiao-expansion
. C:\Users\Brian\esp\esp-idf\export.ps1

idf.py set-target esp32c6
idf.py build
idf.py -p COMx flash monitor
```

Replace `COMx` with the XIAO USB serial port from Device Manager.

## What you should see

**Serial (115200 / USB-Serial-JTAG):** I2C scan listing `0x3C` and `0x51`, then pass/fail lines for OLED, RTC, buzzer, and SD.

**OLED layout (8 rows):**

| Row | Content |
|---|---|
| 0 | `XIAO Expansion` |
| 1–2 | RTC date / time (`YYYY-MM-DD` / `HH:MM:SS`) |
| 3 | `OLED OK/FAIL` and `RTC OK/FAIL` |
| 4 | Buzzer status and button `DOWN` / `up` |
| 5 | SD status (`SD: OK`, `SD: no card`, …) |
| 6 | I2C probe results for `0x3C` / `0x51` |
| 7 | Hint: `Btn=beep` |

On boot the buzzer chirps twice if LEDC init succeeded. Press the user button for another short beep.

If no SD card is inserted, bring-up continues; the OLED shows `SD: no card`.

## RTC note

If the PCF8563 has never been set (or the VL flag indicates a bad clock), firmware loads a default of **2026-07-24 20:00:00** once at init. Insert a CR1220 to keep time across resets.
