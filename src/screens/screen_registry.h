#pragma once

#include <Arduino.h>

#include "screen_runtime.h"

enum ScreenId : uint8_t {
  kEyesScreen = 0,
  kClockScreen,
  kIndoorScreen,
  kWeatherNowScreen,
  kForecastScreen,
  kFocusScreen,
  kSettingsScreen,
};

struct ScreenEntry {
  const char *name;
  void (*draw)(ScreenContext context);
  bool (*enabled)();
  uint32_t refreshIntervalMs;
};

void drawDateTime(ScreenContext context);
void drawIndoor(ScreenContext context);
void drawWeatherNow(ScreenContext context);
void drawForecast(ScreenContext context);
void drawFocus(ScreenContext context);
void drawSettings(ScreenContext context);
uint8_t screenRegistryCount();
const ScreenEntry &screenRegistryAt(uint8_t index);
