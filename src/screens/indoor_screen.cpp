#include "screen_runtime.h"

#include "../icons.h"
#include "../indoor_sensor_service.h"

void drawIndoor(ScreenContext context) {
  Adafruit_SSD1306 &display = context.display;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("INDOOR");

  display.drawBitmap(2, 18, ICON_THERMOMETER, ICON_THERMOMETER_WIDTH,
                     ICON_THERMOMETER_HEIGHT, SSD1306_WHITE);
  if (!indoorSensorReady()) {
    display.setCursor(24, 24);
    display.println("Waiting for");
    display.setCursor(24, 36);
    display.println("BME280 sensor");
    display.setCursor(24, 50);
    display.println("Pads 3.3, G, 5, 6");
    display.display();
    return;
  }

  display.setCursor(24, 17);
  display.print("Temperature");
  char temperature[12];
  snprintf(temperature, sizeof(temperature), "%.1fC", indoorSensorTemperatureC());
  display.setTextSize(2);
  display.setCursor(24, 36);
  display.print(temperature);
  display.setTextSize(1);
  display.drawBitmap(79, 39, ICON_DROPLET, ICON_DROPLET_WIDTH,
                     ICON_DROPLET_HEIGHT, SSD1306_WHITE);
  display.setCursor(94, 42);
  display.printf("%.0f%%", indoorSensorHumidityPercent());
  display.display();
}
