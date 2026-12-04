# Adding a Deskie screen

PlatformIO automatically compiles every `.cpp` file under `src/`, including this folder.

1. Create `<name>_screen.cpp` and draw through the supplied `ScreenContext`.
2. Declare the draw function and add a `ScreenId` in `screen_registry.h` at its display-order position.
3. Add one `ScreenEntry` in `screen_registry.cpp` in the same order: stable name, draw function, enabled callback, refresh interval, and automatic dwell interval in milliseconds. Keep enum values, registry order, and Settings-last position aligned. Use `0` for screens that redraw only after app state changes; use a `dwellIntervalMs` of `0` for boot-only screens.
4. Read weather, Wi-Fi, or other data through service APIs. Keep network requests and persistence outside screen draw functions.
5. Run `pio run`; the registry's compile-time assertion verifies that every screen ID has an entry.

`main.cpp` owns the touchless timed cycle and application lifecycle. Screen modules own their drawing. Shared OLED size and state are passed through `ScreenContext` in `screen_runtime.h`. Eyes is the boot/wait-for-time screen, greetings are rendered by `greeting_screen.cpp`, and Settings displays its QR directly.

Sensor polling belongs in a service module such as `indoor_sensor_service.cpp`; screens should only read its latest values. The DHT11 data line uses board pad 7 and is sampled every five minutes, with ten-second retries until the first valid reading.
