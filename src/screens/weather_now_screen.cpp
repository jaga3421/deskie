#include "screen_runtime.h"

#include "../icons.h"
#include "../weather_service.h"

void drawWeatherNow(ScreenContext context) {
  Adafruit_SSD1306 &display = context.display;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("OUTDOOR");
  String location = weatherServiceLocation();
  if (location.length() > 12) location = location.substring(0, 12);
  display.setCursor(52, 0);
  display.print(location);

  if (!weatherServiceReady()) {
    display.drawBitmap(1, 28, ICON_CLOUD_SUN, ICON_CLOUD_SUN_WIDTH,
                       ICON_CLOUD_SUN_HEIGHT, SSD1306_WHITE);
    display.setCursor(24, 23);
    display.println("Weather isn't");
    display.setCursor(24, 35);
    display.println("ready. Add your");
    display.setCursor(24, 47);
    display.println("place in Settings");
    display.display();
    return;
  }

  display.drawBitmap(2, 18, ICON_CLOUD_SUN, ICON_CLOUD_SUN_WIDTH,
                     ICON_CLOUD_SUN_HEIGHT, SSD1306_WHITE);
  display.setCursor(25, 17);
  display.print(weatherServiceDescription());
  char temperature[8];
  snprintf(temperature, sizeof(temperature), "%dC", weatherServiceTemperatureC());
  display.setTextSize(2);
  display.setCursor(27, 31);
  display.print(temperature);
  display.setTextSize(1);
  display.drawBitmap(79, 39, ICON_DROPLET, ICON_DROPLET_WIDTH,
                     ICON_DROPLET_HEIGHT, SSD1306_WHITE);
  display.setCursor(94, 42);
  display.printf("%d%%", weatherServiceHumidityPercent());
  display.display();
}


