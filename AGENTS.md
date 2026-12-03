# Deskie project notes

## Hardware and workflow

- Board: ESP32-C3 Super Mini; PlatformIO environment `esp32-c3-super-mini`.
- OLED: 128×64 SSD1306 at `0x3C`; SDA pad 5, SCL pad 6. Touch pad 3 cycles screens; pad 4 activates; long pad-4 press resets Focus.
- Flash and serial in one command: `pio run -t upload && pio device monitor --port /dev/cu.usbmodem101 --baud 115200`. Review startup and runtime logs; stop the monitor after useful evidence. Do not play the flash sound unless asked.

## Current firmware

- Screen cycle: Eyes → 12-hour date/time with seconds → Weather now → Forecast → Focus → Settings.
- Clock uses a smaller FreeSans face; PM and seconds use the 5×7 font at the right edge; date uses the OLED's compact built-in font.
- Focus uses a centered eye/title lockup, a small regular-weight timer, a short glitch animation on start/resume, and a monotonic deadline countdown. Navigation stays locked while Focus runs; long-press resets.
- Eyes use an OliEyes-derived Adafruit-GFX module with 20 moods. Boot shows Eyes while time syncs; the idle animation returns after ten minutes without touch.
- Weather shows outdoor model data, refreshes every five minutes, uses 12-hour forecast times, and displays only the location text before the first comma. No indoor sensor is installed.
- The responsive white/aqua Preferences portal controls optional Weather, Forecast, and Focus screens, timer durations, location, auto-scroll, auto-connect, and saved Wi-Fi. Date/time and Eyes are always on. It can remove individual saved networks or clear all.
- Wi-Fi tries saved networks first. If none connect, the local setup AP and server start; from Settings, pad 4 opens the same preferences portal. The AP is `Deskie` at `192.168.4.1`; retain the C3's 8.5 dBm TX-power setting.
- Weather is sourced from Open-Meteo. The OLED omits provider labels; Preferences contains the attribution link required for the CC BY 4.0 data license. If no manual city is set, approximate IP geolocation is used.
- Screen drawing is selected through a small registry in `main.cpp`. Weather, eyes, Wi-Fi provisioning, and the Preferences page have separate source modules; keep future screens or portal UI out of unrelated service code.

## Latest internal QA and flash

- Rendered 128×64 Clock, Weather, Forecast, and Focus previews using the actual Adafruit GFX font bitmaps, built-in 5×7 font, and firmware icon bitmaps. Lit-pixel bounds stayed inside the panel: Clock x3–126/y17–61, Weather x0–110/y0–52, Forecast x0–100/y0–52, Focus x30–96/y2–59.
- Review fixes: station loss now retries saved networks and brings setup back if recovery fails; malformed/duplicate stored Wi-Fi records are compacted; IP location lookup retries after provider failure; changing the manual location clears old weather before fetching the new place; settings validate all values before applying them; forecasts request two days and map snow/freezing WMO codes correctly. The unused eye-idle NVS write was removed, and Preferences HTML now lives in `settings_page.h`.
- The latest build and upload completed with hash verification. Serial showed the station connected and the clock advancing from Eyes after NTP sync; the preceding live boot also confirmed a successful weather response. Focus countdown and start animation still need a hands-on timing check on the physical device.
- The Preferences page and saved screen-toggle behavior still need a phone/browser interaction check.

## Follow-up

- Technical debt: `wifi_portal.cpp` still combines AP/DNS lifecycle, HTTP routes, saved-network storage, and connection retry state. Split these behind small modules/interfaces before adding more provisioning features; preserve a single owner for station/AP transitions.
- Touch-test Focus timing and glitch animation; verify a measured one-minute countdown against wall-clock time.
- Verify Preferences screen toggles persist and alter the navigation cycle.
- Calendar is not implemented. Research recommendation: connect Google Calendar through a small HTTPS OAuth backend and expose a minimal next-event response, keeping refresh tokens off the ESP32. A private iCal URL is easier to prototype but should be treated as a secret.
- Indoor temperature/humidity needs a physical sensor such as SHTC3 or BME280.
