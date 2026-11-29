# Civilization for the Cardputer-Adv (ESP32-S3)

Same game as the CardputerZero build: same simulation core, protocol, radio manager, LoRa driver and settings,
so an Adv and a Zero meet, trade and ally with each other. Only the glue is different:

| | CardputerZero (Linux) | Cardputer-Adv (this folder) |
|---|---|---|
| Screen | /dev/fb0, 320x170 | M5GFX, 240x135 (the UI scales to either) |
| Keys | evdev | M5Cardputer keyboard: **F** up, **X** down, **Z** left, **C** right (also the printed arrows `; . , /`), Space/Enter = enter, `` ` `` or Del = back, 1-4, M, Q; on screen 4: **N** rename, **R** reset. When naming, letters type text and Del is backspace |
| LoRa | SX1262 over spidev + Linux I2C | the same `Sx1262Radio` driver over Arduino SPI (G40/G39/G14, NSS G5, RST G3, BUSY G6) + expander 0x43 |
| Bluetooth | raw HCI | NimBLE, same advert format |
| Saves | ~/.local/share/civ-zero | LittleFS on internal flash |
| Quit | exits to launcher | saves and waits for a key (a microcontroller has no launcher) |

## Build and flash (on your PC)

1. Install [PlatformIO](https://platformio.org/install) (VS Code extension, or `pip install platformio`).
2. Plug the Adv in over USB. If no serial port appears, hold the **G0** button while plugging in (download mode).
3. In this `adv/` folder: `pio run -t upload`, then `pio device monitor`.
4. Keep the whole project folder together: `adv/` builds the shared code from `../core`, `../radio` and `../app`.

## Status: NOT yet run on real hardware

*First real build: 2026-11-28, succeeded (PlatformIO 6.2.0, NimBLE-Arduino 1.4.3). One fix along the way: `NimBLEDevice::init()` returns `void` in 1.4.x, so `open()` now checks `getInitialized()` (adv_ble.h).*

The shared code (core, UI at 240x135, radio manager, SX1262 driver, BLE advert format) is covered by the
test suite on a PC. The Adv-specific files (`src/main.cpp`, `adv_bus.h`, `adv_ble.h`) were written without an ESP32
toolchain and only syntax-checked against stand-in headers. Expect to fix small API mismatches on first build.
Things most likely to need a tweak:

- **Colours wrong / garbled screen**: `pushImage` byte order. Try `M5Cardputer.Display.setSwapBytes(true)` in `setup()`.
- **GPS silent**: M5Stack's page is inconsistent about which of G13/G15 is TX and which is RX; swap `kGpsRx`/`kGpsTx`.
- **"LoRa" never appears**: the Cap is detected by the I2C expander answering at 0x43 on the internal bus. If the
  Adv's I2C helper differs from `M5.In_I2C`, change `exists()` in `adv_bus.h`.
- **Clock**: if the Adv has no usable RTC, game time runs from the last saved moment, so there is no catch-up for
  time spent switched off (the Zero does catch up).

## Matching the Zero

Air settings are defined once (`Sx1262Config` in `radio/sx1262.h`: 915 MHz, SF8, 125 kHz, CR 4/5, TCXO 3.0 V, LDO)
and a test pins them. Outside the US, change the frequency in **both** builds, e.g. 868 MHz for Europe.
The Bluetooth advert format (company id 0xFFFF, tag 0xC7, 24-byte chunks) is shared code as well.
