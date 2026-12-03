#include "screen_runtime.h"

#include "../weather_service.h"

void drawForecast(ScreenContext context) {
  Adafruit_SSD1306 &display = context.display;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  String location = weatherServiceLocation();
  if (location.length() > 18) location = location.substring(0, 18);
  display.setCursor(0, 0);
  display.print(location);
  display.setCursor(0, 11);
  display.println("Next hours");
  if (!weatherServiceReady() || weatherServiceForecastCount() == 0) {
    display.setCursor(3, 31);
    display.println("Forecast unavailable");
    display.display();
    return;
  }
  for (uint8_t i = 0; i < weatherServiceForecastCount() && i < 3; ++i) {
    const WeatherForecastHour hour = weatherServiceForecastAt(i);
    display.setCursor(0, 24 + i * 11);
    display.printf("%s  %dC  rain %d%%", hour.localTime.c_str(), hour.temperatureC,
                   hour.precipitationPercent);
  }
  display.display();
}


