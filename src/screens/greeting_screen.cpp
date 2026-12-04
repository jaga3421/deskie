#include "greeting_screen.h"

void drawWelcomeGreeting(ScreenContext context, const String &name) {
  Adafruit_SSD1306 &display = context.display;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  printCentered(display, "Welcome", 19, 1);
  const String nameLine = name + "!";
  const uint8_t size = nameLine.length() <= 10 ? 2 : 1;
  printCentered(display, nameLine, size == 2 ? 36 : 39, size);
  display.display();
}

void drawHiGreeting(ScreenContext context, uint32_t elapsedMs, const String &name) {
  Adafruit_SSD1306 &display = context.display;
  display.clearDisplay();

  // A small, friendly robot face gently bobs and glances around above the
  // greeting. The animation is deliberately calm and non-romantic.
  const uint8_t bob = (elapsedMs % 1200 < 600) ? 0 : 2;
  const uint8_t glance = static_cast<uint8_t>((elapsedMs / 450) % 3);
  const bool blink = (elapsedMs % 2600) < 120;
  const int16_t x = 46;
  const int16_t y = 3 + bob;

  display.drawLine(63, y, 63, y - 2, SSD1306_WHITE);
  display.drawPixel(63, y - 3, SSD1306_WHITE);
  display.drawRoundRect(x, y, 36, 25, 7, SSD1306_WHITE);

  if (blink) {
    display.drawFastHLine(53, y + 11, 7, SSD1306_WHITE);
    display.drawFastHLine(68, y + 11, 7, SSD1306_WHITE);
  } else {
    const int8_t eyeOffset = glance == 0 ? -1 : glance == 2 ? 1 : 0;
    display.fillCircle(56 + eyeOffset, y + 11, 3, SSD1306_WHITE);
    display.fillCircle(71 + eyeOffset, y + 11, 3, SSD1306_WHITE);
  }
  display.drawPixel(59, y + 18, SSD1306_WHITE);
  display.drawPixel(60, y + 19, SSD1306_WHITE);
  display.drawPixel(61, y + 20, SSD1306_WHITE);
  display.drawPixel(62, y + 20, SSD1306_WHITE);
  display.drawPixel(63, y + 20, SSD1306_WHITE);
  display.drawPixel(64, y + 20, SSD1306_WHITE);
  display.drawPixel(65, y + 20, SSD1306_WHITE);
  display.drawPixel(66, y + 19, SSD1306_WHITE);
  display.drawPixel(67, y + 18, SSD1306_WHITE);

  const bool twinkle = (elapsedMs / 320) % 2 == 0;
  if (twinkle) {
    display.drawPixel(35, y + 11, SSD1306_WHITE);
    display.drawFastVLine(37, y + 9, 5, SSD1306_WHITE);
    display.drawFastHLine(35, y + 11, 5, SSD1306_WHITE);
    display.drawPixel(91, y + 8, SSD1306_WHITE);
    display.drawFastVLine(93, y + 6, 5, SSD1306_WHITE);
    display.drawFastHLine(91, y + 8, 5, SSD1306_WHITE);
  }

  display.setTextColor(SSD1306_WHITE);
  const String greeting = "Hi " + name + "!";
  const uint8_t greetingSize = greeting.length() <= 10 ? 2 : 1;
  printCentered(display, greeting, greetingSize == 2 ? 39 : 43, greetingSize);
  display.display();
}
