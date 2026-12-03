#include "screen_runtime.h"

#include <Fonts/FreeSans9pt7b.h>

#include "../icons.h"
#include "../wifi_portal.h"

void drawFocus(ScreenContext context) {
  Adafruit_SSD1306 &display = context.display;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setFont(&FreeSans9pt7b);
  int16_t titleX1 = 0, titleY1 = 0;
  uint16_t titleWidth = 0, titleHeight = 0;
  display.getTextBounds("Focus", 0, 0, &titleX1, &titleY1, &titleWidth, &titleHeight);
  const int16_t groupX = (kScreenWidth - (ICON_EYE_WIDTH + 4 + titleWidth)) / 2;
  display.drawBitmap(groupX, 4, ICON_EYE, ICON_EYE_WIDTH, ICON_EYE_HEIGHT, SSD1306_WHITE);
  display.setCursor(groupX + ICON_EYE_WIDTH + 4 - titleX1, 14);
  display.print("Focus");
  char remaining[8];
  snprintf(remaining, sizeof(remaining), "%02lu:%02lu",
           static_cast<unsigned long>(context.focusRemainingSeconds / 60),
           static_cast<unsigned long>(context.focusRemainingSeconds % 60));
  display.setFont(&FreeSans9pt7b);
  int16_t x1 = 0, y1 = 0;
  uint16_t width = 0, height = 0;
  display.getTextBounds(remaining, 0, 0, &x1, &y1, &width, &height);
  display.setCursor((kScreenWidth - width) / 2 - x1, 37);
  display.print(remaining);
  display.setFont(nullptr);
  const uint8_t *icon = context.focusRunning ? ICON_PAUSE : ICON_PLAY;
  const uint8_t iconWidth = context.focusRunning ? ICON_PAUSE_WIDTH : ICON_PLAY_WIDTH;
  const uint8_t iconHeight = context.focusRunning ? ICON_PAUSE_HEIGHT : ICON_PLAY_HEIGHT;
  display.drawBitmap((kScreenWidth - iconWidth) / 2, 49, icon, iconWidth,
                     iconHeight, SSD1306_WHITE);
  display.display();
}


void drawFocusStartGlitch(ScreenContext context) {
  Adafruit_SSD1306 &display = context.display;
  char remaining[8];
  snprintf(remaining, sizeof(remaining), "%02lu:%02lu",
           static_cast<unsigned long>(context.focusRemainingSeconds / 60),
           static_cast<unsigned long>(context.focusRemainingSeconds % 60));
  Serial.println("[focus] start_animation=glitch frames=6");
  for (uint8_t frame = 0; frame < 6; ++frame) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setFont(&FreeSans9pt7b);
    int16_t titleX1 = 0, titleY1 = 0;
    uint16_t titleWidth = 0, titleHeight = 0;
    display.getTextBounds("Focus", 0, 0, &titleX1, &titleY1, &titleWidth, &titleHeight);
    const int16_t groupX = (kScreenWidth - (ICON_EYE_WIDTH + 4 + titleWidth)) / 2;
    display.drawBitmap(groupX + ((frame % 3) - 1), 4, ICON_EYE,
                       ICON_EYE_WIDTH, ICON_EYE_HEIGHT, SSD1306_WHITE);
    display.setCursor(groupX + ICON_EYE_WIDTH + 4 - titleX1 + ((frame % 3) - 1), 14);
    display.print("Focus");
    display.getTextBounds(remaining, 0, 0, &titleX1, &titleY1, &titleWidth, &titleHeight);
    display.setCursor((kScreenWidth - titleWidth) / 2 - titleX1 + ((frame * 7) % 5) - 2, 37);
    display.print(remaining);
    if (frame % 2 == 0) {
      const int16_t y = 18 + ((frame * 9) % 30);
      display.drawFastHLine((frame * 17) % 40, y, 26 + (frame * 3), SSD1306_WHITE);
      display.drawFastHLine(76 + (frame % 4), y + 3, 19, SSD1306_WHITE);
    } else {
      display.fillRect(11 + frame * 13, 26 + (frame % 3), 13, 2, SSD1306_WHITE);
    }
    display.setFont(nullptr);
    display.display();
    delay(36);
  }
  Serial.println("[focus] start_animation=complete");
}


