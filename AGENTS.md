# Deskie project notes

## Hardware and workflow

- Board: ESP32-C3 Super Mini; PlatformIO environment `esp32-c3-super-mini`.
- OLED: 128×64 SSD1306 at `0x3C`; SDA pad 5, SCL pad 6. Touch pad 3 cycles screens; pad 4 activates; long pad-4 press resets Focus.
- BME280 wiring: sensor VIN/VCC → board pad `3.3`, GND → `G`, SDA/SDI → `5`, SCL/SCK → `6`. Share SDA/SCL with the OLED. The sensor service checks addresses `0x76` and `0x77`.
- Flash and serial in one command: `pio run -t upload && pio device monitor --port /dev/cu.usbmodem101 --baud 115200`. Review startup and runtime logs; stop the monitor after useful evidence. Do not play the flash sound unless asked.

## Current firmware

- Screen cycle: Eyes → 12-hour date/time with seconds → Indoor temperature/humidity → Outdoor weather → Forecast → Focus → Settings.
- Clock uses a smaller FreeSans face; PM and seconds use the 5×7 font at the right edge; date uses the OLED's compact built-in font.
- Focus uses a centered eye/title lockup, a small regular-weight timer, a short glitch animation on start/resume, and a monotonic deadline countdown. Navigation stays locked while Focus runs; long-press resets.
- Eyes use an OliEyes-derived Adafruit-GFX module with 20 moods. Boot shows Eyes while time syncs; the idle animation returns after ten minutes without touch.
- Weather shows outdoor model data, refreshes every five minutes, uses 12-hour forecast times, and displays only the location text before the first comma.
- Indoor conditions use the optional BME280 on the OLED's shared I²C bus (SDA pad 5, SCL pad 6), sample every five minutes, and show a waiting message until a valid reading is available. The outdoor weather screen is explicitly labeled `OUTDOOR`.
- The responsive white/aqua Preferences portal controls optional Weather, Forecast, and Focus screens, timer durations, location, auto-scroll, auto-connect, and saved Wi-Fi. Date/time and Eyes are always on. It can remove individual saved networks or clear all.
- Wi-Fi tries saved networks first. If none connect, the local setup AP and server start; from Settings, pad 4 opens the same preferences portal. The AP is `Deskie` at `192.168.4.1`; retain the C3's 8.5 dBm TX-power setting.
- Weather is sourced from Open-Meteo. The OLED omits provider labels; Preferences contains the attribution link required for the CC BY 4.0 data license. If no manual city is set, approximate IP geolocation is used.
- Screen rendering is modular under `src/screens/`; `main.cpp` owns input and lifecycle, while `screen_registry.cpp` owns screen order, enablement, and refresh intervals. PlatformIO automatically compiles every `.cpp` under `src/`.
- Saved Wi-Fi records/NVS live in `wifi_network_store.cpp`; station retry sequencing lives in `wifi_portal_connection.cpp`; AP/DNS lifecycle lives in `wifi_portal_access_point.cpp`; HTTP routes live in `wifi_portal_routes.cpp`; `wifi_portal.cpp` coordinates their lifecycle. These Wi-Fi components share a private implementation contract in `wifi_portal_internal.h`.
- Weather data logic lives in `weather_service.cpp`; eyes logic lives in `eye_animation.cpp`; provisioning and Preferences assets are separate from display screens.

## Adding a screen

1. Add one `src/screens/<name>_screen.cpp` module and implement a draw function that accepts `ScreenContext` from `screen_runtime.h`.
2. Add a draw declaration and `ScreenId` in `screen_registry.h`, then add one `ScreenEntry` in `screen_registry.cpp` in the same display order. Keep the enum values, registry order, and Settings-last position aligned. Set its enable callback and redraw interval (`0` for event-only; otherwise milliseconds). The compile-time count check catches a missing entry.
3. Keep module rendering in its own file. Read app or service data through existing service APIs; put new polling/network logic in a service module rather than the draw function.
4. Build with `pio run`. No PlatformIO source list update is needed for new `.cpp` files under `src/`.

## Latest internal QA and flash

- Rendered 128×64 Clock, Weather, Forecast, and Focus previews using the actual Adafruit GFX font bitmaps, built-in 5×7 font, and firmware icon bitmaps. Lit-pixel bounds stayed inside the panel: Clock x3–126/y17–61, Weather x0–110/y0–52, Forecast x0–100/y0–52, Focus x30–96/y2–59.
- Review fixes: station loss now retries saved networks and brings setup back if recovery fails; malformed/duplicate stored Wi-Fi records are compacted; IP location lookup retries after provider failure; changing the manual location clears old weather before fetching the new place; settings validate all values before applying them; forecasts request two days and map snow/freezing WMO codes correctly. The unused eye-idle NVS write was removed, and Preferences HTML now lives in `settings_page.h`.
- Screen rendering, saved-network storage, retry, AP/DNS, and route modules are flashed. The new BME280 screen and 5-minute sensor service build successfully, but this revision is not flashed yet: `/dev/cu.usbmodem1101` disappeared, so the explicit upload failed before opening the port. Once the ESP32 is connected, flash and verify the `[indoor]` startup/sample logs; connect a BME280 breakout to verify live readings. Focus countdown and start animation still need a hands-on timing check on the physical device.
- The Preferences page and saved screen-toggle behavior still need a phone/browser interaction check.

## Follow-up

- Remaining technical debt: the Wi-Fi pieces share mutable state through `wifi_portal_internal.h`, and preference persistence still sits in the coordinator. Encapsulate that state in a controller context and extract preference storage when settings expand; keep one coordinator as the owner of station/AP transition policy.
- Touch-test Focus timing and glitch animation; verify a measured one-minute countdown against wall-clock time.
- Verify Preferences screen toggles persist and alter the navigation cycle.
- Calendar is not implemented. Research recommendation: connect Google Calendar through a small HTTPS OAuth backend and expose a minimal next-event response, keeping refresh tokens off the ESP32. A private iCal URL is easier to prototype but should be treated as a secret.
- Indoor temperature/humidity needs a physical sensor such as SHTC3 or BME280.
