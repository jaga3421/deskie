#include "screen_registry.h"

#include "../eye_animation.h"
#include "focus_screen.h"
#include "screen_runtime.h"
#include "../wifi_portal.h"

namespace {
void drawEyes(ScreenContext) { eyeAnimationUpdate(); }
bool alwaysEnabled() { return true; }
bool indoorEnabled() { return true; }
bool weatherEnabled() { return wifiPortalWeatherScreenEnabled(); }
bool forecastEnabled() { return wifiPortalForecastScreenEnabled(); }
bool focusEnabled() { return wifiPortalFocusScreenEnabled(); }

const ScreenEntry kScreens[] = {
    {"eyes", drawEyes, alwaysEnabled, 0},
    {"date_time", drawDateTime, alwaysEnabled, 1000},
    {"indoor", drawIndoor, indoorEnabled, 60000},
    {"weather_now", drawWeatherNow, weatherEnabled, 60000},
    {"forecast", drawForecast, forecastEnabled, 60000},
    {"focus", drawFocus, focusEnabled, 0},
    {"settings", drawSettings, alwaysEnabled, 0},
};
static_assert(sizeof(kScreens) / sizeof(kScreens[0]) == kSettingsScreen + 1,
              "Every ScreenId must have a registry entry");
}  // namespace

uint8_t screenRegistryCount() { return sizeof(kScreens) / sizeof(kScreens[0]); }
const ScreenEntry &screenRegistryAt(uint8_t index) {
  return kScreens[index < screenRegistryCount() ? index : kEyesScreen];
}
