#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <Wire.h>
#include <qrcode.h>

#include "screens/screen_registry.h"
#include "screens/screen_runtime.h"
#include "screens/focus_screen.h"
#include "eye_animation.h"
#include "indoor_sensor_service.h"
#include "weather_service.h"
#include "wifi_portal.h"

constexpr uint8_t kSdaPin = 5;
constexpr uint8_t kSclPin = 6;
constexpr uint8_t kNextPin = 3;
constexpr uint8_t kActionPin = 4;
constexpr uint8_t kQrWifiVersion = 3;
constexpr uint8_t kQrBufferCapacity = 160;
constexpr uint32_t kTouchDebounceMs = 90;
constexpr uint32_t kLongPressMs = 1200;
constexpr uint32_t kBootEyesMinimumMs = 5000;
constexpr uint32_t kIdleEyesDelayMs = 10UL * 60UL * 1000UL;

Adafruit_SSD1306 display(kScreenWidth, kScreenHeight, &Wire, -1);
bool focusRunning = false;
uint32_t focusRemainingSeconds = 25UL * 60UL;

namespace {
bool displayReady = false;
uint8_t activeScreen = kEyesScreen;
bool waitingForInitialTimeSync = true;
bool settingsQrVisible = false;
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

ScreenContext makeScreenContext() {
  return {display, focusRunning, focusRemainingSeconds};
}

bool intervalElapsed(uint32_t since, uint32_t intervalMs) {
  return static_cast<int32_t>(millis() - since) >= static_cast<int32_t>(intervalMs);
}

bool renderQr(const String &payload, uint8_t version, uint8_t scale,
              uint8_t border, int16_t x, int16_t y) {
  QRCode qr;
  uint8_t qrBuffer[kQrBufferCapacity] = {};
  const int8_t qrStatus = qrcode_initText(&qr, qrBuffer, version, ECC_LOW, payload.c_str());
  display.clearDisplay();
  if (qrStatus != 0 || qr.size != 4 * version + 17) {
    display.setTextColor(SSD1306_WHITE);
    printCentered(display, "QR ERROR", 22, 1);
    printCentered(display, "Try again", 38, 1);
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
  if (activeScreen >= screenRegistryCount()) {
    activeScreen = kEyesScreen;
    Serial.println("[screen] invalid_screen_index reset_to=eyes");
  }
  const ScreenEntry &screen = screenRegistryAt(activeScreen);
  screen.draw(makeScreenContext());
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
  for (uint8_t attempt = 0; attempt < screenRegistryCount(); ++attempt) {
    activeScreen = (activeScreen + 1) % screenRegistryCount();
    if (screenRegistryAt(activeScreen).enabled()) break;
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
      drawFocusStartGlitch(makeScreenContext());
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
  indoorSensorBegin();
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
  indoorSensorLoop();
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
      intervalElapsed(bootStartedAt, kBootEyesMinimumMs)) {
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
    if (remainingMs == 0) {
      focusRunning = false;
      focusRemainingSeconds = 0;
      Serial.println("[focus] complete navigation_unlocked=true");
      if (activeScreen == kFocusScreen) screenRegistryAt(activeScreen).draw(makeScreenContext());
    } else if (newRemaining != focusRemainingSeconds) {
      focusRemainingSeconds = newRemaining;
      if (activeScreen == kFocusScreen) screenRegistryAt(activeScreen).draw(makeScreenContext());
    }
  }
  if (activeScreen == kEyesScreen || idleEyesMode) eyeAnimationUpdate();
  if (!idleEyesMode && !focusRunning && activeScreen != kEyesScreen &&
      intervalElapsed(lastInputAt, kIdleEyesDelayMs)) {
    screenBeforeIdle = activeScreen;
    idleEyesMode = true;
    Serial.println("[eyes] idle_mode_started after_s=600");
  }
  if (wifiPortalAutoScroll() && !focusRunning && !idleEyesMode &&
      activeScreen != kEyesScreen && intervalElapsed(lastInputAt, 10000) &&
      intervalElapsed(lastRenderAt, 10000)) {
    lastInputAt = now;
    nextScreen();
  }
  const ScreenEntry &activeScreenEntry = screenRegistryAt(activeScreen);
  if (!idleEyesMode && activeScreenEntry.refreshIntervalMs &&
      intervalElapsed(lastRenderAt, activeScreenEntry.refreshIntervalMs)) {
    activeScreenEntry.draw(makeScreenContext());
    lastRenderAt = millis();
    Serial.printf("[screen] refreshed name=%s interval_ms=%lu\n", activeScreenEntry.name,
                  static_cast<unsigned long>(activeScreenEntry.refreshIntervalMs));
  }
}
