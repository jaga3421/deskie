# Adding a Deskie screen

PlatformIO automatically compiles every `.cpp` file under `src/`, including this folder.

1. Create `<name>_screen.cpp` and draw through the supplied `ScreenContext`.
2. Declare the draw function and add a `ScreenId` in `screen_registry.h` at its display-order position.
3. Add one `ScreenEntry` in `screen_registry.cpp` in the same order: stable name, draw function, enabled callback, and refresh interval in milliseconds. Keep enum values, registry order, and Settings-last position aligned. Use `0` for screens that redraw only after input or state changes.
4. Read weather, Wi-Fi, or other data through service APIs. Keep network requests and persistence outside screen draw functions.
5. Run `pio run`; the registry's compile-time assertion verifies that every screen ID has an entry.

`main.cpp` owns navigation, touch input, and application lifecycle. Screen modules own their drawing. Shared OLED size and state are passed through `ScreenContext` in `screen_runtime.h`.

Sensor polling belongs in a service module such as `indoor_sensor_service.cpp`; screens should only read its latest values. The BME280 uses the same I²C bus as the OLED and is sampled every five minutes.
