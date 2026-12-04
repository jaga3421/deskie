#include "screen_runtime.h"

#include "../icons.h"
#include "../weather_service.h"

namespace {
void drawWeatherIcon(Adafruit_SSD1306 &display, int16_t x, int16_t y) {
  display.drawBitmap(x, y, ICON_CLOUD_SUN, ICON_CLOUD_SUN_WIDTH,
                     ICON_CLOUD_SUN_HEIGHT, SSD1306_WHITE);
  if (!weatherServiceReady()) {
    // Until conditions arrive, show a neutral cloud instead of guessing day/night.
    display.fillRect(x + 7, y, 13, 9, SSD1306_BLACK);
  } else if (!weatherServiceIsDay()) {
    // Replace the sun rays with a crescent while leaving the cloud intact.
    display.fillRect(x + 7, y, 13, 9, SSD1306_BLACK);
    display.fillCircle(x + 13, y + 5, 4, SSD1306_WHITE);
    display.fillCircle(x + 15, y + 3, 4, SSD1306_BLACK);
  }
}
}  // namespace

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
    drawWeatherIcon(display, 1, 28);
    display.setCursor(24, 23);
    display.println("Weather isn't");
    display.setCursor(24, 35);
    display.println("ready. Add your");
    display.setCursor(24, 47);
    display.println("place in Settings");
    display.display();
    return;
  }

  drawWeatherIcon(display, 2, 18);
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


