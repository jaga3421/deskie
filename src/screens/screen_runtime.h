#pragma once

#include <Adafruit_SSD1306.h>
#include <Arduino.h>

constexpr uint16_t kScreenWidth = 128;
constexpr uint16_t kScreenHeight = 64;

struct ScreenContext {
  Adafruit_SSD1306 &display;
  bool focusRunning;
  uint32_t focusRemainingSeconds;
};

void printCentered(Adafruit_SSD1306 &display, const String &text, uint8_t y, uint8_t size);
