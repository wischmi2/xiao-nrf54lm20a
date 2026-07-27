# XIAO nRF54LM20A Sense — NCS Project

Freestanding nRF Connect SDK project for the Seeed XIAO nRF54LM20A Sense.

- **NCS version:** v3.3.0 (`C:\ncs\v3.3.0`)
- **Board target:** `xiao_nrf54lm20a/nrf54lm20a/cpuapp`
- **Board root:** `platform-seeedboards/zephyr`
- **Apps:**
  - `application/blinky` — Sense IMU + PDM mic + nPM1300 fuel gauge
  - `application/expansion_bringup` — Expansion Base OLED / RTC / buzzer / button / SD

## Expansion Base bring-up

Seat the XIAO nRF54LM20A Sense on the Seeed Expansion Base, then build/flash
[`application/expansion_bringup`](application/expansion_bringup/README.md).

That README covers Expansion Base + nPM1300 power paths, OLED UI, button/buzzer,
build/flash, troubleshooting, and ideas for Grove / SD logging / BLE / low power.

## Sense blinky (on-module sensors)

- Powers Sense rails via `power_en` + nPM1300 LDO1 (3.3 V)
- Reads accel/gyro every 500 ms
- Streams 16 kHz mono PDM mic blocks and logs RMS level
- Reads nPM1300 fuel gauge: voltage, current, temperature, SoC, TTE, TTF
- Maps mic level to blue PWM LED brightness
- Logs on UART20 @ 115200

Uses Nordic's example Li-Po battery model (`src/battery_model.inc`). For best accuracy with your cell, replace it with a profile from nPM PowerUP.

## Notes

- `platform-seeedboards/zephyr/boards/arm/xiao_nrf54l15` was removed locally because it conflicts with the `xiao_nrf54l15` board already in NCS v3.3.0.
- On PowerShell, quote `-DBOARD_ROOT=...` so the path is not split after `C:`.
- Overlay remaps PMIC I2C to P1.18/P1.17 and disables USB HS (not needed for this demo).

## Build

```powershell
nrfutil sdk-manager toolchain launch --ncs-version v3.3.0 --chdir C:\ncs\v3.3.0 -- `
  west build -p -b xiao_nrf54lm20a/nrf54lm20a/cpuapp `
  -d C:/Users/Brian/xiao-nrf54lm20a/application/blinky/build `
  C:/Users/Brian/xiao-nrf54lm20a/application/blinky `
  -- "-DBOARD_ROOT=C:/Users/Brian/xiao-nrf54lm20a/platform-seeedboards/zephyr"
```

## Flash

Connect the board over USB-C, then:

```powershell
nrfutil device list

nrfutil sdk-manager toolchain launch --ncs-version v3.3.0 --chdir C:\ncs\v3.3.0 -- `
  west flash -d C:/Users/Brian/xiao-nrf54lm20a/application/blinky/build
```

Open the board serial port (often listed next to CMSIS-DAP) at **115200** baud to see IMU and mic logs.
