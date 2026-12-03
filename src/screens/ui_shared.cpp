#include "screen_runtime.h"

void printCentered(Adafruit_SSD1306 &display, const String &text, uint8_t y, uint8_t size) {
  display.setTextSize(size);
  int16_t x1 = 0, y1 = 0;
  uint16_t width = 0, height = 0;
  display.getTextBounds(text, 0, y, &x1, &y1, &width, &height);
  const int16_t x = (kScreenWidth - width) / 2;
  display.setCursor(max<int16_t>(0, x), y);
  display.print(text);
}


