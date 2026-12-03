# Deskie by JJ

A small desk companion built around an ESP32-C3 Super Mini and a 128×64 SSD1306 OLED. Deskie shows a clock, local weather, a short forecast, a Focus timer, and animated eyes. Touch buttons cycle through the screens and control Focus.

## Hardware

| Part | Board pad |
|---|---:|
| OLED SDA | 5 |
| OLED SCL | 6 |
| Next screen touch output | 3 |
| Action / Focus touch output | 4 |
| OLED power | 3.3 V |
| OLED ground | G |

The OLED uses I²C address `0x3C`. The touch inputs are active high and use the board's pulldown configuration.

## Screens and controls

- **Eyes:** expressive idle animation. At startup it remains visible until time sync; idle eyes return after ten minutes without a touch.
- **Date and time:** 12-hour local clock with seconds.
- **Weather now:** outdoor temperature and humidity, using a manually selected city or approximate IP geolocation.
- **Forecast:** three near-term hourly entries.
- **Focus:** configurable countdown. Tap the action pad to start, pause, or resume; hold it to reset. While running, navigation is locked.
- **Settings:** tap the action pad to open the local settings portal. It includes optional screen toggles, timer durations, location, Wi-Fi management, and auto-scroll.

Pad **3** advances to the next enabled screen. Pad **4** activates the current screen. Date/time and Eyes are always enabled. Weather, Forecast, and Focus can be toggled in Preferences.

## Build and flash

Install [PlatformIO Core](https://platformio.org/install/cli) and connect the board over USB. Use the serial port assigned to your board; this development Mac currently sees `/dev/cu.usbmodem101`.

```sh
pio run -t upload && pio device monitor --port /dev/cu.usbmodem101 --baud 115200
```

The firmware logs Wi-Fi attempts, time synchronization, weather requests, screen transitions, and touch events. Stop the serial monitor with Ctrl+C after reviewing the output.

## Wi-Fi and settings

At boot, Deskie tries saved networks first. If none connect, it starts the `Deskie` setup network and displays its password and a QR code on the OLED. Scan the QR to open the local Wi-Fi setup page. When already online, open the Settings screen and tap pad 4 to start the preferences portal.

Wi-Fi credentials are stored in the ESP32's NVS preferences and are not included in this repository. The preferences page can remove one saved network or clear all saved networks.

## Weather and privacy

Weather values are outdoor model data, not indoor sensor readings. Current conditions refresh every five minutes. If no city is configured, approximate location is looked up from the public IP address. Open-Meteo weather-data attribution and its CC BY 4.0 license link are available in Preferences.

## Assets and licenses

- Animated eyes are adapted from OliEyes; see [assets/eyes-OliEyes-LICENSE.txt](assets/eyes-OliEyes-LICENSE.txt).
- OLED bitmap icons are generated from Bootstrap Icons; see [assets/icons/LICENSE.txt](assets/icons/LICENSE.txt).
- `flash_complete.wav` is the optional flash-completion sound asset.
