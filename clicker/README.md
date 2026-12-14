# Deskie BLE Clicker

Standalone BLE HID keyboard firmware for the ESP32-C3 Super Mini and classic ESP32 Dev Module. Both profiles use the C3 BLE Keyboard fork with NimBLE.

## Board profiles

- ESP32-C3 Super Mini: `pio run -d clicker -e esp32-c3-super-mini-clicker`. Button GPIO4; common onboard blue LED GPIO8, active-low.
- Classic ESP32 Dev Module (ESP32-D0WD-V3): `pio run -d clicker -e esp32dev-clicker`. Button GPIO4; common onboard LED GPIO2, active-high.

GPIO labels and built-in LED routing/polarity can differ by board clone. The button input is GPIO4 with internal pull-up, so connect a momentary switch between GPIO4 and GND; no resistor or 5 V connection is needed.

## Controls

- Power on: advertises as **Deskie Clicker** for BLE pairing/reconnection.
- Single press: sends Right Arrow. It waits 350 ms to distinguish a double press.
- Double press within 350 ms: sends Left Arrow.
- Hold for 5 seconds: clears stored BLE bonds and restarts advertising; pair again from the computer.
- While disconnected, the configured status LED blinks rapidly (100 ms on / 100 ms off). While connected, it gives one short flash every 5 seconds.

The operating system may retain its old pairing record after the device clears its bond. If pairing fails after a reset, forget **Deskie Clicker** in the computer's Bluetooth settings and pair again.

After flashing, inspect serial at 115200 baud for `[BOOT]`, `[BLE]`, `[STATUS]`, `[INPUT]`, and `[HID]` diagnostics.
