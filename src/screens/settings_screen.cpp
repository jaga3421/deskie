#include "screen_runtime.h"

#include "../icons.h"

void drawSettings(ScreenContext context) {
  Adafruit_SSD1306 &display = context.display;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.drawBitmap((kScreenWidth - ICON_GEAR_WIDTH) / 2, 5, ICON_GEAR,
                     ICON_GEAR_WIDTH, ICON_GEAR_HEIGHT, SSD1306_WHITE);
  printCentered(display, "Settings", 27, 1);
  printCentered(display, "Tap for QR", 46, 1);
  display.display();
}


