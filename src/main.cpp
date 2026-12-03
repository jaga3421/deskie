#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <Wire.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <qrcode.h>

#include "eye_animation.h"
#include "icons.h"
#include "weather_service.h"
#include "wifi_portal.h"

constexpr uint8_t kSdaPin = 5;
constexpr uint8_t kSclPin = 6;
constexpr uint8_t kNextPin = 3;
constexpr uint8_t kActionPin = 4;
constexpr uint16_t kScreenWidth = 128;
constexpr uint16_t kScreenHeight = 64;
constexpr uint8_t kQrWifiVersion = 3;
constexpr uint8_t kQrBufferCapacity = 160;
constexpr uint8_t kScreenCount = 6;
constexpr uint32_t kTouchDebounceMs = 90;
constexpr uint32_t kLongPressMs = 1200;
constexpr uint32_t kBootEyesMinimumMs = 5000;
constexpr uint32_t kIdleEyesDelayMs = 10UL * 60UL * 1000UL;

Adafruit_SSD1306 display(kScreenWidth, kScreenHeight, &Wire, -1);

namespace {
// Screen order: eyes → date/time → weather now → forecast → Focus → settings.
constexpr uint8_t kEyesScreen = 0;
constexpr uint8_t kClockScreen = 1;
constexpr uint8_t kWeatherNowScreen = 2;
constexpr uint8_t kForecastScreen = 3;
constexpr uint8_t kFocusScreen = 4;
constexpr uint8_t kSettingsScreen = 5;

struct ScreenEntry {
  const char *name;
  void (*draw)();
  bool (*enabled)();
};

void drawDateTime();
void drawWeatherNow();
void drawForecast();
void drawFocus();
void drawSettings();
void drawEyesEntry() { eyeAnimationUpdate(); }
bool screenAlwaysEnabled() { return true; }
bool weatherScreenEnabled() { return wifiPortalWeatherScreenEnabled(); }
bool forecastScreenEnabled() { return wifiPortalForecastScreenEnabled(); }
bool focusScreenEnabled() { return wifiPortalFocusScreenEnabled(); }

const ScreenEntry kScreenRegistry[kScreenCount] = {
    {"eyes", drawEyesEntry, screenAlwaysEnabled},
    {"date_time", drawDateTime, screenAlwaysEnabled},
    {"weather_now", drawWeatherNow, weatherScreenEnabled},
    {"forecast", drawForecast, forecastScreenEnabled},
    {"focus", drawFocus, focusScreenEnabled},
    {"settings", drawSettings, screenAlwaysEnabled},
};

bool displayReady = false;
uint8_t activeScreen = kEyesScreen;
bool waitingForInitialTimeSync = true;
bool settingsQrVisible = false;
bool focusRunning = false;
uint32_t focusRemainingSeconds = 25UL * 60UL;
uint32_t focusDeadlineMs = 0;
uint32_t lastInputAt = 0;
uint32_t lastRenderAt = 0;
uint32_t lastProvisioningPageAt = 0;
uint32_t bootStartedAt = 0;
bool provisioningInstructionsVisible = false;
bool idleEyesMode = false;
uint8_t screenBeforeIdle = kClockScreen;
uint8_t previousTouchState[2] = {};
uint32_t touchChangedAt[2] = {};
uint32_t touchPressedAt[2] = {};
bool longPressHandled[2] = {};
bool touchStable[2] = {};

void printCentered(const String &text, uint8_t y, uint8_t size) {
  display.setTextSize(size);
  int16_t x1 = 0, y1 = 0;
  uint16_t width = 0, height = 0;
  display.getTextBounds(text, 0, y, &x1, &y1, &width, &height);
  const int16_t x = (kScreenWidth - width) / 2;
  display.setCursor(max<int16_t>(0, x), y);
  display.print(text);
}

bool renderQr(const String &payload, uint8_t version, uint8_t scale,
              uint8_t border, int16_t x, int16_t y) {
  QRCode qr;
  uint8_t qrBuffer[kQrBufferCapacity] = {};
  const int8_t qrStatus = qrcode_initText(&qr, qrBuffer, version, ECC_LOW, payload.c_str());
  display.clearDisplay();
  if (qrStatus != 0 || qr.size != 4 * version + 17) {
    display.setTextColor(SSD1306_WHITE);
    printCentered("QR ERROR", 22, 1);
    printCentered("Try again", 38, 1);
    display.display();
    Serial.printf("[oled] qr_render_failed status=%d version=%u payload_bytes=%u qr_size=%u\n",
                  qrStatus, version, static_cast<unsigned>(payload.length()), qr.size);
    return false;
  }
  display.fillScreen(SSD1306_WHITE);
  for (uint8_t row = 0; row < qr.size; ++row) {
    for (uint8_t col = 0; col < qr.size; ++col) {
      if (qrcode_getModule(&qr, col, row)) {
        display.fillRect(x + (col + border) * scale, y + (row + border) * scale,
                         scale, scale, SSD1306_BLACK);
      }
    }
  }
  display.display();
  Serial.printf("[oled] qr_rendered modules=%u scale=%u payload_bytes=%u\n",
                qr.size, scale, static_cast<unsigned>(payload.length()));
  return true;
}

void drawWifiQr() {
  constexpr uint8_t modules = 4 * kQrWifiVersion + 17;
  constexpr uint8_t scale = 2;
  constexpr uint8_t border = 1;
  constexpr int16_t total = (modules + border * 2) * scale;
  const int16_t x = (static_cast<int16_t>(kScreenWidth) - total) / 2;
  const int16_t y = (static_cast<int16_t>(kScreenHeight) - total) / 2;
  renderQr(wifiPortalQrPayload(), kQrWifiVersion, scale, border, x, y);
  Serial.printf("[oled] wifi_qr ssid=%s url=http://192.168.4.1/\n",
                wifiPortalSetupSsid().c_str());
}

void drawProvisioningInstructions() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 3);
  display.println("WI-FI SETUP READY");
  display.setCursor(0, 17);
  display.print("Network: ");
  display.println(wifiPortalSetupSsid());
  display.setCursor(0, 29);
  if (wifiPortalSetupPassword().isEmpty()) display.println("Security: OPEN");
  else { display.print("Key: "); display.println(wifiPortalSetupPassword()); }
  display.setCursor(0, 42);
  display.println("Scan QR to open setup");
  display.setCursor(0, 54);
  display.println("192.168.4.1");
  display.display();
  Serial.printf("[oled] setup_instructions ssid=%s\n", wifiPortalSetupSsid().c_str());
}

void drawDateTime() {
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

void drawWeatherNow() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  String location = weatherServiceLocation();
  if (location.length() > 21) location = location.substring(0, 21);
  display.setCursor(0, 0);
  display.println(location);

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

void drawForecast() {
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

void drawFocus() {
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
           static_cast<unsigned long>(focusRemainingSeconds / 60),
           static_cast<unsigned long>(focusRemainingSeconds % 60));
  display.setFont(&FreeSans9pt7b);
  int16_t x1 = 0, y1 = 0;
  uint16_t width = 0, height = 0;
  display.getTextBounds(remaining, 0, 0, &x1, &y1, &width, &height);
  display.setCursor((kScreenWidth - width) / 2 - x1, 37);
  display.print(remaining);
  display.setFont(nullptr);
  const uint8_t *icon = focusRunning ? ICON_PAUSE : ICON_PLAY;
  const uint8_t iconWidth = focusRunning ? ICON_PAUSE_WIDTH : ICON_PLAY_WIDTH;
  const uint8_t iconHeight = focusRunning ? ICON_PAUSE_HEIGHT : ICON_PLAY_HEIGHT;
  display.drawBitmap((kScreenWidth - iconWidth) / 2, 49, icon, iconWidth,
                     iconHeight, SSD1306_WHITE);
  display.display();
}

void drawFocusStartGlitch() {
  char remaining[8];
  snprintf(remaining, sizeof(remaining), "%02lu:%02lu",
           static_cast<unsigned long>(focusRemainingSeconds / 60),
           static_cast<unsigned long>(focusRemainingSeconds % 60));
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

void drawSettings() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.drawBitmap((kScreenWidth - ICON_GEAR_WIDTH) / 2, 5, ICON_GEAR,
                     ICON_GEAR_WIDTH, ICON_GEAR_HEIGHT, SSD1306_WHITE);
  printCentered("Settings", 27, 1);
  printCentered("Tap for QR", 46, 1);
  display.display();
}

void renderScreen() {
  lastRenderAt = millis();
  if (!wifiPortalStationConnected() && wifiPortalSetupApActive()) {
    if (provisioningInstructionsVisible) drawProvisioningInstructions();
    else drawWifiQr();
    return;
  }
  if (settingsQrVisible && activeScreen == kSettingsScreen) {
    drawWifiQr();
    return;
  }
  if (activeScreen >= kScreenCount) {
    activeScreen = kEyesScreen;
    Serial.println("[screen] invalid_screen_index reset_to=eyes");
  }
  const ScreenEntry &screen = kScreenRegistry[activeScreen];
  screen.draw();
  Serial.printf("[screen] shown index=%u name=%s\n", activeScreen, screen.name);
}

void nextScreen() {
  if (focusRunning) {
    Serial.println("[screen] navigation_locked reason=focus_running");
    return;
  }
  if (waitingForInitialTimeSync && !wifiPortalTimeReady()) {
    Serial.println("[screen] navigation_waiting_for_time_sync eyes_remain_visible=true");
    return;
  }
  if (idleEyesMode) idleEyesMode = false;
  for (uint8_t attempt = 0; attempt < kScreenCount; ++attempt) {
    activeScreen = (activeScreen + 1) % kScreenCount;
    if (kScreenRegistry[activeScreen].enabled()) break;
  }
  settingsQrVisible = false;
  renderScreen();
}

void handleActionTap() {
  lastInputAt = millis();
  bootStartedAt = millis();
  if (activeScreen == kFocusScreen) {
    if (focusRunning) {
      const uint32_t now = millis();
      const int32_t untilDeadline = static_cast<int32_t>(focusDeadlineMs - now);
      focusRemainingSeconds = untilDeadline > 0
                                  ? (static_cast<uint32_t>(untilDeadline) + 999UL) / 1000UL
                                  : 0;
      focusRunning = false;
    } else {
      if (focusRemainingSeconds == 0) {
        focusRemainingSeconds = static_cast<uint32_t>(wifiPortalFocusMinutes()) * 60UL;
      }
      drawFocusStartGlitch();
      focusRunning = true;
      focusDeadlineMs = millis() + focusRemainingSeconds * 1000UL;
    }
    Serial.printf("[focus] %s remaining_s=%lu\n", focusRunning ? "started_or_resumed" : "paused",
                  static_cast<unsigned long>(focusRemainingSeconds));
    renderScreen();
  } else if (activeScreen == kSettingsScreen) {
    if (!settingsQrVisible) {
      wifiPortalStartSettings();
      settingsQrVisible = wifiPortalSetupApActive();
      Serial.printf("[settings] portal_ap=%s http=%s page=preferences_only\n",
                    settingsQrVisible ? "up" : "failed",
                    settingsQrVisible ? "up" : "down");
    } else {
      settingsQrVisible = false;
      Serial.println("[settings] qr_closed portal_remains_available=true");
    }
    renderScreen();
  }
}

void handleTouchPin(uint8_t index, uint8_t pin) {
  const bool raw = digitalRead(pin) == HIGH;
  const uint32_t now = millis();
  if (raw != (previousTouchState[index] != 0)) {
    previousTouchState[index] = raw ? 1 : 0;
    touchChangedAt[index] = now;
  }
  if (now - touchChangedAt[index] < kTouchDebounceMs) return;
  if (raw != touchStable[index]) {
    touchStable[index] = raw;
    if (raw) {
      if (idleEyesMode) {
        idleEyesMode = false;
        activeScreen = screenBeforeIdle;
      }
      touchPressedAt[index] = now;
      longPressHandled[index] = false;
      lastInputAt = now;
      Serial.printf("[touch] button=%u event=pressed\n", index + 1);
    } else {
      const uint32_t held = now - touchPressedAt[index];
      Serial.printf("[touch] button=%u event=released duration_ms=%lu\n", index + 1,
                    static_cast<unsigned long>(held));
      if (!longPressHandled[index]) {
        if (index == 0) nextScreen(); else handleActionTap();
      }
    }
  }
  if (index == 1 && touchStable[index] && !longPressHandled[index] &&
      now - touchPressedAt[index] >= kLongPressMs && activeScreen == kFocusScreen) {
    longPressHandled[index] = true;
    focusRunning = false;
    focusRemainingSeconds = static_cast<uint32_t>(wifiPortalFocusMinutes()) * 60UL;
    focusDeadlineMs = 0;
    Serial.printf("[focus] reset remaining_s=%lu\n",
                  static_cast<unsigned long>(focusRemainingSeconds));
    renderScreen();
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("[boot] Deskie screens starting");
  Serial.printf("[boot] oled=128x64 i2c=0x3C sda_pad=%u scl_pad=%u touch_next_pad=%u touch_action_pad=%u\n",
                kSdaPin, kSclPin, kNextPin, kActionPin);
  pinMode(kNextPin, INPUT_PULLDOWN);
  pinMode(kActionPin, INPUT_PULLDOWN);
  Wire.begin(kSdaPin, kSclPin);
  Wire.setClock(100000);
  displayReady = display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  Serial.printf("[oled] init_%s\n", displayReady ? "ok" : "failed");
  if (displayReady) eyeAnimationBegin();
  weatherServiceBegin();
  wifiPortalBegin();
  focusRemainingSeconds = static_cast<uint32_t>(wifiPortalFocusMinutes()) * 60UL;
  lastInputAt = millis();
  lastProvisioningPageAt = millis();
  Serial.printf("[screen] boot_state first=eyes station=%s setup_ap=%s wait_for_ntp=true\n",
                wifiPortalStationConnected() ? "connected" : "disconnected",
                wifiPortalSetupApActive() ? "up" : "down");
  renderScreen();
}

void loop() {
  wifiPortalLoop();
  weatherServiceLoop();
  const uint32_t now = millis();
  static bool previousConnected = false;
  static bool previousSetupAp = false;
  static bool stateObserved = false;
  const bool connected = wifiPortalStationConnected();
  const bool setupAp = wifiPortalSetupApActive();
  if (!stateObserved || connected != previousConnected || setupAp != previousSetupAp) {
    stateObserved = true;
    previousConnected = connected;
    previousSetupAp = setupAp;
    lastProvisioningPageAt = millis();
    provisioningInstructionsVisible = false;
    renderScreen();
  }

  if (waitingForInitialTimeSync && wifiPortalTimeReady() &&
      now - bootStartedAt >= kBootEyesMinimumMs) {
    waitingForInitialTimeSync = false;
    activeScreen = kClockScreen;
    Serial.println("[screen] initial_time_synced transition=eyes_to_date_time");
    renderScreen();
  }
  if (!connected && setupAp && millis() - lastProvisioningPageAt >= 7000) {
    lastProvisioningPageAt = millis();
    provisioningInstructionsVisible = !provisioningInstructionsVisible;
    renderScreen();
  }

  handleTouchPin(0, kNextPin);
  handleTouchPin(1, kActionPin);
  if (focusRunning) {
    const int32_t untilDeadline = static_cast<int32_t>(focusDeadlineMs - now);
    const uint32_t remainingMs = untilDeadline > 0 ? static_cast<uint32_t>(untilDeadline) : 0;
    const uint32_t newRemaining = (remainingMs + 999UL) / 1000UL;
    if (newRemaining != focusRemainingSeconds) {
      focusRemainingSeconds = newRemaining;
      if (activeScreen == kFocusScreen) drawFocus();
    }
    if (remainingMs == 0) {
      focusRunning = false;
      focusRemainingSeconds = 0;
      Serial.println("[focus] complete navigation_unlocked=true");
    }
  }
  if (activeScreen == kEyesScreen || idleEyesMode) eyeAnimationUpdate();
  if (!idleEyesMode && !focusRunning && activeScreen != kEyesScreen &&
      now - lastInputAt >= kIdleEyesDelayMs) {
    screenBeforeIdle = activeScreen;
    idleEyesMode = true;
    Serial.println("[eyes] idle_mode_started after_s=600");
  }
  if (wifiPortalAutoScroll() && !focusRunning && !idleEyesMode &&
      activeScreen != kEyesScreen && now - lastInputAt >= 10000 && now - lastRenderAt >= 10000) {
    lastInputAt = now;
    nextScreen();
  }
  if (activeScreen == kClockScreen && !idleEyesMode && now - lastRenderAt >= 1000) drawDateTime();
  if (activeScreen == kWeatherNowScreen && now - lastRenderAt >= 60000) drawWeatherNow();
  if (activeScreen == kForecastScreen && now - lastRenderAt >= 60000) drawForecast();
}
