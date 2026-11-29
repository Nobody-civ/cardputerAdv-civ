# Flashing civ-zero to the Cardputer-Adv

Built: 2026-11-28 (PlatformIO, `espressif32@6.9.0`, ESP32-S3, 8 MB flash layout)
Firmware size: 980,816 bytes (29.3% of the app partition). RAM: 35,120 / 327,680.

Three files, three addresses (standard ESP32-S3 layout):

| File             | Address  |
|------------------|----------|
| `bootloader.bin` | `0x0000` |
| `partitions.bin` | `0x8000` |
| `firmware.bin`   | `0x10000`|

## Option 1 — PlatformIO (device plugged into this PC)

From the `adv/` folder:

    pio run -t upload
    pio device monitor      # serial log @ 115200 (USB-CDC, appears as a COM port)

If no serial port appears when plugging in: hold the **G0** button while plugging in USB (download mode).

## Option 2 — M5Burner (M5Stack's GUI flasher, any PC)

1. Download M5Burner from M5Stack's website and install.
2. Plug the Adv in (hold G0 if the port doesn't appear).
3. In M5Burner add all three files with the addresses above, then press **Start**.
   (You only *need* firmware.bin if the bootloader/partition table are already on the chip
   — a fresh device needs all three.)

## Option 3 — esptool (command line)

    esptool.py --chip esp32s3 --baud 1500000 write_flash 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin

(`pio` bundles esptool: `.pio/.../esptool.py` or `pip install esptool`.)

## After flashing

- Watch the serial monitor: the app starts, asks you to name your people, and runs on a 60 s tick.
- Keys: Z left / C right switch screens, F up / X down, M mute, 1–4 jump, Q quit (asks first).
- Screen 4 (Radio): N rename, R reset, K redeem a code.
- Saves persist in LittleFS across power cycles.

## First-run caveats (from adv/README.md — this build has not been run on real hardware yet)

- Colours wrong / garbled screen → `M5Cardputer.Display.setSwapBytes(true)` in `setup()`.
- GPS silent → swap `kGpsRx`/`kGpsTx` (M5Stack's page is inconsistent about G13/G15).
- "LoRa" never appears → check the Cap's I2C expander (0x43) detection in `adv_bus.h`.
- No RTC on the Adv → no catch-up after power-off time (the CardputerZero does catch up).
