# Deskie OLED project notes

## Hardware and workflow

- Board: ESP32-C3 Super Mini; PlatformIO environment `esp32-c3-super-mini`.
- OLED: 128×64 SSD1306 at `0x3C`; SDA pad 6, SCL pad 5.
- Indoor sensor: DHT11 data on board pad 7, powered from 3.3 V and G. Reject invalid, out-of-range, and all-zero samples; log rejected readings and keep the screen in a waiting state until a valid reading arrives.
- Build with `pio run`. User authorizes flashing when requested. Keep upload and serial monitoring in one command, show the live output, and stop reading when logs establish success or failure rather than waiting for the monitor to exit.

## Current OLED flow

- There are no touch inputs; screens cycle automatically. Date/time is always enabled and uses a 12-hour clock.
- During Wi-Fi connection or time synchronization, show the animated eyes. After setup Wi-Fi connects, show `Welcome, <name>!`; after time sync, show an animated `Hi <name>!` greeting. The default name is `Friend`.
- Cycle order: eyes, date/time, indoor, current outdoor weather, forecast, Settings. Eyes, indoor, current weather, and forecast have settings toggles; Date & Time cannot be disabled. Eye animation can be disabled and eyes still present the time-sync waiting state.
- Standard screen duration defaults to 10 seconds and is configurable (5–120 seconds). Settings displays its QR for 5 seconds by default (3–30 configurable), while the local preferences server remains available after the QR leaves the screen.
- Preferences include location autocomplete (suggestions after three characters), Wi-Fi reconnect, greeting name, and screen toggles. Clear all saved Wi-Fi removes credentials, disconnects the station, turns off Wi-Fi, and restarts into setup mode.
- Pomodoro/Focus is removed from preferences and firmware sources.
- Settings includes a firmware version and a manual GitHub `main` update check. `src/firmware_version.h` and root `version.json` must be kept in sync for releases. The page offers download and contact links when a newer version is available.

## Adding a screen

1. Add `src/screens/<name>_screen.cpp` and draw through `ScreenContext` in `screen_runtime.h`.
2. Add a `ScreenId`, draw declaration, and matching `ScreenEntry` in `screen_registry.cpp`. Keep Settings last and preserve the registry count assertion.
3. Set refresh and dwell intervals in the registry. Put polling/network work in service modules, not rendering functions.
4. PlatformIO builds `.cpp` files under `src/` automatically. Run `pio run`; flash only when authorized.

## Progress and remaining checks

- Version `0.1.0` is implemented on `feature/oled-welcome-flow`. `pio run` succeeds; the image uses 41,388 bytes RAM and 1,246,305 bytes flash (95.1% of the app partition). The ESP32-C3 was flashed and serial-verified on 2026-12-05 (USB serial MAC `44:B1:76:17:9B:74`). Logs confirmed OLED ACK at `0x3C`, DHT11 `30.6 C / 64.4%`, Wi-Fi reconnect, `Friend` greeting default, time sync, location/weather fetch, Date/Time → Indoor → Weather → Forecast → Settings, and the five-second Settings QR. After QR exit, HTTP stayed up and Settings mode remained selected so the same local URL continues serving preferences. Flash and serial monitor were run together in one command; a non-PTY monitor attempt failed, then the PTY run succeeded. Completion sound played for 0.7 seconds at half system volume.
- Last known device verification (2026-12-05, USB serial MAC `44:B1:76:17:9B:74`): OLED I2C ACK at `0x3C`; DHT11 sampled `30.9 C / 65.1%` on pad 7; Wi-Fi, time sync, weather fetch, and cycle through indoor, outdoor, forecast, and Settings QR were logged. Earlier build used 41,372 bytes RAM and 1,232,809 bytes flash (94.1% of app partition); rebuild after current changes before flashing.
- Clear-all Wi-Fi restart is implemented with a delayed HTTP response, saved credential removal, connection-attempt cancellation, server/DNS shutdown, station disconnect, Wi-Fi radio off, and reboot into setup mode. This destructive path was not triggered during verification; verify it from the preferences page when desired. The manual update check fetches `version.json` from GitHub in the phone browser so TLS code does not consume the firmware partition headroom.
- Technical debt: Wi-Fi portal modules share mutable state via `wifi_portal_internal.h`; the screen registry and preferences API are the extension points for additional modules. The firmware image is close to the 1,310,720-byte app partition limit, so check size when adding libraries/features.


## BLE clicker

- Standalone BLE HID clicker firmware lives in `clicker/`; it supports ESP32-C3 Super Mini and classic ESP32 Dev Module profiles. Both use PlatformIO Espressif 32 6.12.0 / Arduino Core 2.0.17, the C3 BLE Keyboard fork, and NimBLE-Arduino 1.4.2.
- Button: GPIO4 to GND with `INPUT_PULLUP`. One click sends Right Arrow; a second press within 350 ms sends Left Arrow; holding for five seconds clears BLE bonds and restarts pairing. BLE name: `Deskie Clicker`.
- Per-target LED: C3 Super Mini uses GPIO8 active-low; classic ESP32 Dev Module (ESP32-D0WD-V3) uses GPIO2 active-high. LED wiring/polarity can vary by clone.
- Build C3: `pio run -d clicker -e esp32-c3-super-mini-clicker`. Build classic ESP32: `pio run -d clicker -e esp32dev-clicker`. Keep upload and serial monitoring on one command line; select the currently detected port.
- Verified on 2026-12-14 with classic ESP32-D0WD-V3, USB serial MAC `1c:c3:ab:a2:27:c0`: standard ESP32 profile built and flashed; upload hash passed; serial confirmed BLE HID initialized and advertising. It had not paired yet (`connected=no`), and no GPIO button event was captured. Pair and verify single-click, double-click, five-second bond clearing, reconnect, and LED cadence. The C3 profile is retained for the original Super Mini board.
- Technical debt: verify GPIO4 press/release and HID reports on each board profile, and confirm the classic board's GPIO2 LED polarity against its exact clone.
