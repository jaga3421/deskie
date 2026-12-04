#include "screen_registry.h"

#include "../eye_animation.h"
#include "screen_runtime.h"
#include "../wifi_portal.h"

namespace {
void drawEyes(ScreenContext) { eyeAnimationUpdate(); }
bool alwaysEnabled() { return true; }
bool eyesEnabled() { return wifiPortalEyesEnabled(); }
bool indoorEnabled() { return wifiPortalIndoorScreenEnabled(); }
bool weatherEnabled() { return wifiPortalWeatherScreenEnabled(); }
bool forecastEnabled() { return wifiPortalForecastScreenEnabled(); }

const ScreenEntry kScreens[] = {
    {"eyes", drawEyes, eyesEnabled, 0, 10000},
    {"date_time", drawDateTime, alwaysEnabled, 1000, 10000},
    {"indoor", drawIndoor, indoorEnabled, 60000, 15000},
    {"weather_now", drawWeatherNow, weatherEnabled, 60000, 15000},
    {"forecast", drawForecast, forecastEnabled, 60000, 15000},
    {"settings", drawSettings, alwaysEnabled, 0, 5000},
};
static_assert(sizeof(kScreens) / sizeof(kScreens[0]) == kSettingsScreen + 1,
              "Every ScreenId must have a registry entry");
}  // namespace

uint8_t screenRegistryCount() { return sizeof(kScreens) / sizeof(kScreens[0]); }
const ScreenEntry &screenRegistryAt(uint8_t index) {
  const uint8_t safeIndex = index < screenRegistryCount()
                                ? index
                                : static_cast<uint8_t>(kEyesScreen);
  return kScreens[safeIndex];
}
