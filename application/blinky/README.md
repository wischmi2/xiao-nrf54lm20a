# XIAO nRF54LM20A Sense demo

Board target: `xiao_nrf54lm20a/nrf54lm20a/cpuapp`  
Board root: `platform-seeedboards/zephyr`  
NCS: v3.3.0

## Features

- IMU + fuel gauge logs while idle
- **BOOT button** starts/stops mic recording (max 5 s, 16 kHz mono PCM)
- WAV sent over **BLE NUS** as device name `XIAO-MIC`
- Green LED on while recording; blue LED blinks during BLE transfer

## Build / flash

```powershell
$boardRoot = "C:/Users/Brian/xiao-nrf54lm20a/platform-seeedboards/zephyr"
nrfutil sdk-manager toolchain launch --ncs-version v3.3.0 --chdir C:\ncs\v3.3.0 -- `
  west build -p -b xiao_nrf54lm20a/nrf54lm20a/cpuapp `
  -d C:/Users/Brian/xiao-nrf54lm20a/application/blinky/build `
  C:/Users/Brian/xiao-nrf54lm20a/application/blinky `
  -- "-DBOARD_ROOT=$boardRoot"

nrfutil sdk-manager toolchain launch --ncs-version v3.3.0 --chdir C:\ncs\v3.3.0 -- `
  west flash -d C:/Users/Brian/xiao-nrf54lm20a/application/blinky/build
```

## Receive WAV on PC

```powershell
python -m pip install bleak
python C:\Users\Brian\xiao-nrf54lm20a\application\blinky\scripts\ble_recorder_receiver.py
```

1. Run the script (it scans for `XIAO-MIC` and enables NUS notifications)
2. Press **BOOT** on the XIAO to start recording (green LED)
3. Press **BOOT** again (or wait 5 s) to stop and send
4. Script saves `xiao_mic_YYYYMMDD_HHMMSS.wav` in the current directory

## Serial console (COM25)

If you see `FileNotFoundError` / `could not open port 'COM25'`:

1. **Close** Cursor’s Serial Monitor (and any other terminal using COM25)
2. Unplug/replug the XIAO USB cable
3. Prefer `\\.\COM25` for ports above COM9, or rename the port to COM5–COM8 in Device Manager

Serial baud: **115200**. BLE receive does **not** need the serial port open.
