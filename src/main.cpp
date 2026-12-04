#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <Wire.h>
#include <qrcode.h>

#include "screens/greeting_screen.h"
#include "screens/screen_registry.h"
#include "screens/screen_runtime.h"
#include "eye_animation.h"
#include "indoor_sensor_service.h"
#include "weather_service.h"
#include "wifi_portal.h"

constexpr uint8_t kSdaPin = 6;
constexpr uint8_t kSclPin = 5;
constexpr uint8_t kQrWifiVersion = 3;
constexpr uint8_t kQrBufferCapacity = 160;
constexpr uint32_t kWelcomeDurationMs = 2000;
constexpr uint32_t kGreetingDurationMs = 4000;
constexpr uint32_t kGreetingFrameMs = 70;

Adafruit_SSD1306 display(kScreenWidth, kScreenHeight, &Wire, -1);

namespace {
bool displayReady = false;
uint8_t oledI2cAddress = 0x3C;
uint8_t activeScreen = kEyesScreen;
bool waitingForInitialTimeSync = true;
bool setupWelcomePending = false;
bool welcomeVisible = false;
uint32_t greetingStartedAt = 0;
uint32_t screenEnteredAt = 0;
uint32_t lastRenderAt = 0;
uint32_t lastGreetingFrameAt = 0;

ScreenContext makeScreenContext() { return {display}; }

bool intervalElapsed(uint32_t since, uint32_t intervalMs) {
  return static_cast<int32_t>(millis() - since) >= static_cast<int32_t>(intervalMs);
}

void renderScreen();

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

void drawQr(const String &payload, const char *kind) {
  constexpr uint8_t modules = 4 * kQrWifiVersion + 17;
  constexpr uint8_t scale = 2;
  constexpr uint8_t border = 1;
  constexpr int16_t total = (modules + border * 2) * scale;
  const int16_t x = (static_cast<int16_t>(kScreenWidth) - total) / 2;
  const int16_t y = (static_cast<int16_t>(kScreenHeight) - total) / 2;
  renderQr(payload, kQrWifiVersion, scale, border, x, y);
  Serial.printf("[oled] %s_qr payload=%s\n", kind, payload.c_str());
}

void drawWifiQr() {
  drawQr(wifiPortalQrPayload(), "wifi_setup");
}

bool detectOledAddress() {
  constexpr uint8_t kCandidateAddresses[] = {0x3C, 0x3D};
  for (const uint8_t address : kCandidateAddresses) {
    Wire.beginTransmission(address);
    const uint8_t result = Wire.endTransmission();
    Serial.printf("[oled] i2c_probe address=0x%02X ack=%s result=%u\n",
                  address, result == 0 ? "yes" : "no", result);
    if (result == 0) {
      oledI2cAddress = address;
      return true;
    }
  }
  Serial.println("[oled] i2c_probe_failed expected_addresses=0x3C,0x3D check_3.3v_gnd_sda_pad6_scl_pad5");
  return false;
}

bool settingsQrActive() {
  return activeScreen == kSettingsScreen && wifiPortalSettingsActive();
}

void enterScreen(uint8_t index) {
  if (index >= screenRegistryCount()) index = kClockScreen;
  if (activeScreen == kSettingsScreen && index != kSettingsScreen && wifiPortalSettingsActive()) {
    wifiPortalStopSettings();
    Serial.println("[settings] qr_closed server_kept=true reason=screen_cycle");
  }
  activeScreen = index;
  screenEnteredAt = millis();
  if (activeScreen == kSettingsScreen) {
    wifiPortalStartSettings();
    Serial.printf("[settings] qr=%s mode=%s\n",
                  wifiPortalSettingsActive() ? "shown" : "failed",
                  wifiPortalStationConnected() ? "same_wifi_url" : "setup_ap_url");
  }
  renderScreen();
}

void renderScreen() {
  lastRenderAt = millis();
  if (!displayReady) return;
  if (!wifiPortalStationConnected() && wifiPortalSetupApActive()) {
    drawWifiQr();
    return;
  }
  if (welcomeVisible) {
    drawWelcomeGreeting(makeScreenContext(), wifiPortalGreetingName());
    Serial.println("[screen] shown name=welcome");
    return;
  }
  if (activeScreen == kEyesScreen) {
    if (wifiPortalEyesEnabled()) {
      eyeAnimationUpdate();
    } else {
      display.clearDisplay();
      display.setTextColor(SSD1306_WHITE);
      printCentered(display, "Syncing time", 29, 1);
      display.display();
    }
    return;
  }
  if (activeScreen == kSettingsScreen) {
    if (!wifiPortalSettingsActive()) wifiPortalStartSettings();
    if (wifiPortalStationConnected()) {
      drawQr(String("http://") + wifiPortalStationIp() + "/", "settings_url");
    } else {
      drawWifiQr();
    }
    return;
  }
  if (activeScreen >= screenRegistryCount()) activeScreen = kClockScreen;
  const ScreenEntry &screen = screenRegistryAt(activeScreen);
  screen.draw(makeScreenContext());
  Serial.printf("[screen] shown index=%u name=%s\n", activeScreen, screen.name);
}

void advanceScreen() {
  uint8_t candidate = activeScreen;
  for (uint8_t attempt = 0; attempt < screenRegistryCount(); ++attempt) {
    candidate = (candidate + 1) % screenRegistryCount();
    if (screenRegistryAt(candidate).enabled()) {
      enterScreen(candidate);
      return;
    }
  }
  enterScreen(kClockScreen);
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("[boot] Deskie screens starting touchless_auto_cycle=true");
  Serial.printf("[boot] oled=128x64 i2c=0x3C sda_pad=%u scl_pad=%u\n", kSdaPin, kSclPin);
  Wire.begin(kSdaPin, kSclPin);
  Wire.setClock(100000);
  const bool oledAcknowledged = detectOledAddress();
  indoorSensorBegin();
  displayReady = oledAcknowledged && display.begin(SSD1306_SWITCHCAPVCC, oledI2cAddress);
  Serial.printf("[oled] init_%s address=0x%02X\n",
                displayReady ? "ok" : "failed", oledI2cAddress);
  if (displayReady) eyeAnimationBegin();
  weatherServiceBegin();
  wifiPortalBegin();
  setupWelcomePending = wifiPortalSetupApActive() && !wifiPortalStationConnected();
  activeScreen = kEyesScreen;
  screenEnteredAt = millis();
  Serial.printf("[screen] boot_state first=eyes station=%s setup_ap=%s welcome_pending=%s\n",
                wifiPortalStationConnected() ? "connected" : "disconnected",
                wifiPortalSetupApActive() ? "up" : "down",
                setupWelcomePending ? "yes" : "no");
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
    const bool setupJustConnected = stateObserved && previousSetupAp && connected;
    stateObserved = true;
    previousConnected = connected;
    previousSetupAp = setupAp;
    if (setupJustConnected && setupWelcomePending) {
      setupWelcomePending = false;
      welcomeVisible = true;
      greetingStartedAt = now;
    Serial.printf("[screen] setup_wifi_connected greeting=Welcome name=\"%s\"\n",
                  wifiPortalGreetingName().c_str());
    }
    renderScreen();
  }

  if (welcomeVisible && intervalElapsed(greetingStartedAt, kWelcomeDurationMs)) {
    welcomeVisible = false;
    Serial.println("[screen] welcome_complete next=eyes_until_time_sync");
    renderScreen();
  }

  if (!welcomeVisible && waitingForInitialTimeSync &&
      activeScreen == kEyesScreen && wifiPortalTimeReady()) {
    waitingForInitialTimeSync = false;
    activeScreen = kClockScreen;
    screenEnteredAt = now;
    greetingStartedAt = now;
    Serial.printf("[screen] time_synced greeting=Hi_%s duration_ms=4000\n",
                  wifiPortalGreetingName().c_str());
    if (displayReady) {
      drawHiGreeting(makeScreenContext(), 0, wifiPortalGreetingName());
    } else {
      Serial.println("[screen] greeting_render_skipped reason=oled_not_ready");
    }
    lastGreetingFrameAt = now;
  }
  if (!welcomeVisible && activeScreen == kClockScreen && wifiPortalTimeReady() && greetingStartedAt &&
      intervalElapsed(greetingStartedAt, kGreetingDurationMs)) {
    greetingStartedAt = 0;
    screenEnteredAt = millis();
    renderScreen();
    Serial.println("[screen] greeting_complete next=date_time duration_ms=10000");
  }

  const bool setupQrActive = !connected && setupAp;
  const bool greetingActive = welcomeVisible ||
      (activeScreen == kClockScreen && greetingStartedAt != 0 && wifiPortalTimeReady());
  if (displayReady && !setupQrActive && !settingsQrActive() && greetingActive &&
      intervalElapsed(lastGreetingFrameAt, kGreetingFrameMs)) {
    if (welcomeVisible) drawWelcomeGreeting(makeScreenContext(), wifiPortalGreetingName());
    else drawHiGreeting(makeScreenContext(), now - greetingStartedAt,
                            wifiPortalGreetingName());
    lastGreetingFrameAt = now;
  }

  if (displayReady && !setupQrActive && !settingsQrActive() &&
      activeScreen == kEyesScreen && wifiPortalEyesEnabled()) {
    eyeAnimationUpdate();
  }

  if (displayReady && !setupQrActive && !greetingActive) {
    const ScreenEntry &entry = screenRegistryAt(activeScreen);
    const uint32_t dwellIntervalMs = activeScreen == kSettingsScreen
                                        ? wifiPortalSettingsQrDurationMs()
                                        : wifiPortalScreenDurationMs();
    if (entry.dwellIntervalMs && intervalElapsed(screenEnteredAt, dwellIntervalMs)) {
      advanceScreen();
    } else if (entry.refreshIntervalMs && intervalElapsed(lastRenderAt, entry.refreshIntervalMs)) {
      renderScreen();
      Serial.printf("[screen] refreshed name=%s interval_ms=%lu\n", entry.name,
                    static_cast<unsigned long>(entry.refreshIntervalMs));
    }
  }
}
