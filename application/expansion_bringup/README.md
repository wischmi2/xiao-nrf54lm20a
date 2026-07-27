# Expansion Base Bring-up — XIAO nRF54LM20A Sense

NCS/Zephyr app for a **Seeed XIAO nRF54LM20A Sense** seated on the **Expansion Base for XIAO**.

It exercises Expansion Base peripherals plus the on-module **nPM1300** fuel gauge and
**LSM6DS3TR-C** IMU, and shows status (including accel/gyro every 5 s) on the OLED.

| Stack | Value |
|---|---|
| SDK | nRF Connect SDK **v3.3.0** (`C:\ncs\v3.3.0`) |
| Board target | `xiao_nrf54lm20a/nrf54lm20a/cpuapp` |
| Board root | `platform-seeedboards/zephyr` |
| Console | UART / CMSIS-DAP serial @ **115200** |

---

## Hardware setup

1. Seat the **nRF54LM20A Sense** firmly on the Expansion Base.
2. Power:
   - **USB-C** on the Expansion Base or XIAO for flash / bench power, and/or
   - LiPo on the paths described below.
3. Expansion Base **power switch** only affects the **expansion board’s** battery path (see [Power & batteries](#power--batteries)).
4. Optional: FAT-formatted microSD in the Expansion Base slot.
5. Optional: CR1220 in the RTC holder so PCF8563 keeps time.

### Buttons (they look the same)

| Button | Location | Function |
|---|---|---|
| **RESET** | Closer to **USB-C** | Hardware reset (boot chirp only) |
| **User** | Closer to **battery / LiPo** area | **Short press** → next OLED page; **hold** → buzzer |

---

## What this app exercises

| Peripheral | Where | Interface | Notes |
|---|---|---|---|
| OLED SSD1306 128×64 | Expansion Base | I2C `0x3C` (D4/D5) | Status UI |
| RTC PCF8563 | Expansion Base | I2C `0x51` | Time on OLED; set once if unset |
| Passive buzzer | Expansion Base | PWM on **D3** | Hold user button |
| User button | Expansion Base | **D1** (active low) | Hold to buzz |
| MicroSD | Expansion Base | SPI (`spi23`), CS **D2** | Writes `/SD:/bringup.txt` |
| **nPM1300** charger / gauge | **On XIAO Sense** | `pmic_i2c` (P1.18/P1.17) | V, I, T, SoC, VBUS, charge mode, TTE/TTF |
| **LSM6DS3TR-C** IMU | **On XIAO Sense** | I2C30 @ `0x6A` | Accel/gyro on OLED every 5 s |

Pin map (XIAO header → nRF54LM20A):

| Function | XIAO pin | Notes |
|---|---|---|
| I2C SDA/SCL | D4 / D5 | OLED + RTC |
| Buzzer | D3 | PWM20 → P1.29 |
| User button | D1 | Pull-up, active low |
| SD CS / SCK / MISO / MOSI | D2 / D8 / D9 / D10 | `spi23` |

---

## Power & batteries (important)

There are **two separate battery paths**:

| Path | Connector | Measured by nPM1300? | Expansion ON/OFF switch? |
|---|---|---|---|
| **XIAO Sense** | `BAT+` / `BAT-` pads on the **module** | **Yes** (IBAT / SoC) | No |
| **Expansion Base** | JST on the **expansion board** | **No** | **Yes** |

### Why OLED may show `VBUS pwr` or `no IBAT`

- **`VBUS pwr`** — USB is supplying the system; battery current (IBAT) is often ~0. Expected.
- **`no IBAT`** — USB unplugged and IBAT ≈ 0. Usually means there is **no cell on the XIAO BAT pads** (power is coming from the Expansion Base JST or residual rails). For real discharge current / SoC, connect a 3.7 V LiPo to **XIAO BAT+/BAT-**.
- **`+NNNmA` / `-NNNmA`** — IBAT through the nPM1300 (charge / discharge).

### Expansion Base ON/OFF switch

- Controls the **expansion board battery path only**.
- With **USB plugged in**, the XIAO usually **stays powered** (USB bypasses that switch).
- With **only** the expansion JST battery: OFF cuts power; after ON again, press **RESET** if it does not reboot (or briefly plug USB).
- It is **not** a hard kill switch for the nRF54 / nPM1300 ship mode.

### Fuel-gauge accuracy

SoC / TTE / TTF use Nordic’s fuel-gauge library and `src/battery_model.inc` (same example model as `application/blinky`). For best accuracy, replace that file with a profile from **nPM PowerUP** for your cell.

---

## OLED pages

Zephyr’s default CFB font is **10×16**, so a 128×64 OLED only shows **4 rows**. Accel/gyro
are on their own pages — **short-press the user button** to cycle:

| Page | Content |
|---|---|
| **Status** | Title, RTC time, voltage/SoC, `USB`/`BAT` + charge mode |
| **Accel** | X/Y/Z in m/s² (sample every **5 s**) |
| **Gyro** | X/Y/Z in rad/s (sample every **5 s**) |

Hold the user button for the buzzer (unchanged).

---

## Build

```powershell
nrfutil sdk-manager toolchain launch --ncs-version v3.3.0 --chdir C:\ncs\v3.3.0 -- `
  west build -p -b xiao_nrf54lm20a/nrf54lm20a/cpuapp `
  -d C:/Users/Brian/xiao-nrf54lm20a/application/expansion_bringup/build `
  C:/Users/Brian/xiao-nrf54lm20a/application/expansion_bringup `
  -- "-DBOARD_ROOT=C:/Users/Brian/xiao-nrf54lm20a/platform-seeedboards/zephyr"
```

Quote `-DBOARD_ROOT=...` in PowerShell so `C:` is not split.

## Flash

```powershell
nrfutil device list

nrfutil sdk-manager toolchain launch --ncs-version v3.3.0 --chdir C:\ncs\v3.3.0 -- `
  west flash -d C:/Users/Brian/xiao-nrf54lm20a/application/expansion_bringup/build
```

Open the CMSIS-DAP serial port (e.g. COM27) at **115200**.

---

## What else you can do with this board combo

### Already in this repo

| App / area | Path | Ideas |
|---|---|---|
| Sense blinky | [`application/blinky`](../blinky) | IMU (LSM6DS3TR-C), PDM mic, nPM1300, BLE NUS mic streaming |
| Expansion samples (Seeed) | `platform-seeedboards/examples/zephyr-expansion-base-for-xiao/` | Standalone OLED, RTC, buzzer, SD, SHT31 Grove, LVGL OLED |
| Other Seeed Zephyr demos | `platform-seeedboards/examples/` | GPIO, ADC, BLE LBS, GPS, e-paper, round display, etc. |

### Natural next features (Expansion + Sense)

- **Grove sensors** on Expansion Base I2C/UART/analog (SHT31, etc.) — show readings on OLED
- **Log to SD** — periodic CSV of SoC / IMU / RTC timestamp
- **BLE** — advertise battery SoC + button events (extend blinky’s NUS or add a simple GATT battery service)
- **Low power** — nPM1300 ship/hibernate, System OFF, wake on user button / RTC alarm
- **Mic + OLED** — RMS / “sound level” bar (reuse blinky DMIC)
- **IMU gestures** — tap/tilt to change OLED pages
- **Better fuel gauge** — custom `battery_model.inc` from nPM PowerUP for your LiPo
- **Multi-page UI** — short press cycles OLED pages (status / battery / SD)

### Hardware notes for nRF54LM20A Sense

- On-module: nRF54LM20A, **nPM1300**, RGB LED, user button, IMU, PDM mic (Sense)
- Debugger: CMSIS-DAP over USB (Seeed), flash via `west flash` / OpenOCD
- Do **not** assume Expansion Base examples for older XIAOs map 1:1 without checking overlays (this app’s board overlay is nRF54LM20A-specific)

---

## Troubleshooting

| Symptom | Likely cause | Fix |
|---|---|---|
| OLED / RTC missing on I2C | Module not seated / power | Reseat; power switch ON if on expansion battery |
| Current always 0 / `no IBAT` | Cell on Expansion JST only | Put LiPo on **XIAO BAT+/BAT-** |
| `VBUS pwr` with USB in | Normal | Unplug USB to see discharge IBAT |
| Switch OFF works, ON does not boot | Needs clean POR | Press **RESET**, or brief USB plug |
| USB in → switch does nothing | Expected | Switch does not cut USB power |
| SD fail | No card / not FAT | Insert FAT card; `SD: no card` is OK for bring-up |
| Buzzer only on boot | Wrong button | Use user button near battery, **hold** it |
