#include "screen_runtime.h"

#include <Fonts/FreeSans12pt7b.h>

#include "eye_animation.h"
#include "../wifi_portal.h"

void drawDateTime(ScreenContext context) {
  Adafruit_SSD1306 &display = context.display;
  if (!wifiPortalTimeReady()) {
    eyeAnimationUpdate();
    return;
  }
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  const String time = wifiPortalLocalTime();
  const String clock = time.substring(0, 5);
  display.setFont(&FreeSans12pt7b);
  display.setCursor(2, 40);
  display.print(clock);
  display.setFont(nullptr);
  display.setTextSize(1);
  display.setCursor(116, 17);
  display.print(time.substring(6));
  display.setCursor(116, 33);
  display.print(wifiPortalLocalSeconds());
  display.setCursor(3, 55);
  display.print(wifiPortalLocalDate());
  display.display();
}


