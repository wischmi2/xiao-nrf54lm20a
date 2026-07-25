#!/usr/bin/env python3
"""Receive a WAV clip from the XIAO Sense over BLE Nordic UART Service (NUS).

Requires: pip install bleak

Usage:
  python C:\\Users\\Brian\\xiao-nrf54lm20a\\application\\blinky\\scripts\\ble_recorder_receiver.py
"""

from __future__ import annotations

import argparse
import asyncio
import sys
from datetime import datetime
from pathlib import Path

try:
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError
except ImportError:
    sys.exit("bleak not installed. Run: python -m pip install bleak")

NUS_SERVICE_UUID = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
NUS_TX_UUID = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
DEFAULT_NAME = "XIAO-MIC"


async def find_device(name: str, timeout: float):
    print(f"Scanning for '{name}' ({timeout:.0f}s)...")
    best = None
    best_rssi = -999

    def cb(dev, adv):
        nonlocal best, best_rssi
        local = adv.local_name or dev.name or ""
        uuids = [u.lower() for u in (adv.service_uuids or [])]
        if local != name and name.lower() not in local.lower() and NUS_SERVICE_UUID not in uuids:
            return
        rssi = adv.rssi if adv.rssi is not None else -100
        if rssi > best_rssi:
            best = dev
            best_rssi = rssi
            print(f"  seen {dev.address} name={local!r} rssi={rssi}")

    async with BleakScanner(detection_callback=cb):
        await asyncio.sleep(timeout)

    if best is None:
        print(f"Device '{name}' not found.", file=sys.stderr)
        print("Keep the board near the PC (RSSI better than -80).", file=sys.stderr)
        return None, None

    if best_rssi < -85:
        print(
            f"Warning: weak signal (rssi={best_rssi}). Move the board closer to the PC.",
            file=sys.stderr,
        )
    return best, best_rssi


async def connect_with_retries(address: str, timeout: float, retries: int) -> BleakClient:
    last_err: Exception | None = None
    for attempt in range(1, retries + 1):
        print(f"Connect attempt {attempt}/{retries} to {address} ...")
        client = BleakClient(address, timeout=timeout)
        try:
            await client.connect()
            # Windows often needs a short settle before GATT ops.
            await asyncio.sleep(0.5)
            if not client.is_connected:
                raise BleakError("connected flag false after connect()")
            # Force a services refresh by touching the services property.
            _ = client.services
            print("Connected.")
            return client
        except Exception as exc:  # noqa: BLE001 - surface bleak/OS errors
            last_err = exc
            print(f"  failed: {exc}", file=sys.stderr)
            try:
                await client.disconnect()
            except Exception:
                pass
            await asyncio.sleep(1.0)
    raise BleakError(f"Could not connect after {retries} tries: {last_err}")


async def receive(name: str, out_path: Path, scan_timeout: float, idle_timeout: float) -> int:
    device, rssi = await find_device(name, scan_timeout)
    if device is None:
        return 1

    print(f"Using {device.address} (rssi={rssi})")
    chunks: list[bytes] = []
    last_rx = asyncio.get_running_loop().time()

    def on_notify(_handle: int, data: bytearray) -> None:
        nonlocal last_rx
        chunks.append(bytes(data))
        last_rx = asyncio.get_running_loop().time()
        total = sum(len(c) for c in chunks)
        print(f"\rReceived {total} bytes", end="", flush=True)

    client = await connect_with_retries(device.address, timeout=30.0, retries=5)
    try:
        print("Enabling NUS notifications")
        print("On the board: press BOOT to record, press again to stop/send")
        await client.start_notify(NUS_TX_UUID, on_notify)

        while True:
            await asyncio.sleep(0.5)
            if chunks and (asyncio.get_running_loop().time() - last_rx) > idle_timeout:
                break
            if not client.is_connected:
                print("\nDisconnected")
                break

        try:
            await client.stop_notify(NUS_TX_UUID)
        except Exception:
            pass
    finally:
        try:
            await client.disconnect()
        except Exception:
            pass

    print()
    payload = b"".join(chunks)
    if not payload:
        print("No data received", file=sys.stderr)
        return 2

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(payload)
    print(f"Saved {len(payload)} bytes -> {out_path.resolve()}")
    if payload[:4] != b"RIFF":
        print("Warning: payload does not start with RIFF (not a WAV?)", file=sys.stderr)
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="BLE NUS WAV receiver for XIAO-MIC")
    parser.add_argument("-n", "--name", default=DEFAULT_NAME, help="BLE device name")
    parser.add_argument(
        "-o",
        "--output",
        type=Path,
        default=None,
        help="Output WAV path (default: xiao_mic_YYYYMMDD_HHMMSS.wav)",
    )
    parser.add_argument("-t", "--scan-timeout", type=float, default=12.0)
    parser.add_argument(
        "--idle-timeout",
        type=float,
        default=2.0,
        help="Seconds of silence after last chunk before saving",
    )
    args = parser.parse_args()

    out = args.output
    if out is None:
        stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
        out = Path.cwd() / f"xiao_mic_{stamp}.wav"

    try:
        return asyncio.run(receive(args.name, out, args.scan_timeout, args.idle_timeout))
    except KeyboardInterrupt:
        print("\nInterrupted")
        return 130
    except BleakError as exc:
        print(f"BLE error: {exc}", file=sys.stderr)
        print("Tips: put the board next to the PC, then retry.", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
