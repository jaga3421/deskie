#include <Arduino.h>
#include <BleKeyboard.h>
#include <NimBLEDevice.h>

namespace {
constexpr uint8_t kButtonPin = 4;       // GPIO4; switch to GND.
#ifndef CLICKER_STATUS_LED_PIN
#define CLICKER_STATUS_LED_PIN 8
#endif
#ifndef CLICKER_STATUS_LED_ACTIVE_LOW
#define CLICKER_STATUS_LED_ACTIVE_LOW 1
#endif
constexpr uint8_t kStatusLedPin = CLICKER_STATUS_LED_PIN;
constexpr bool kStatusLedActiveLow = CLICKER_STATUS_LED_ACTIVE_LOW != 0;
constexpr uint8_t kLedOnLevel = kStatusLedActiveLow ? LOW : HIGH;
constexpr uint8_t kLedOffLevel = kStatusLedActiveLow ? HIGH : LOW;
constexpr uint32_t kDebounceMs = 25;
constexpr uint32_t kDoubleClickMs = 350;
constexpr uint32_t kLongPressMs = 5000;
constexpr uint32_t kConnectedLedPeriodMs = 5000;
constexpr uint32_t kPairingPatternPeriodMs = 2000;
constexpr uint32_t kLedPulseMs = 100;
constexpr uint32_t kDisconnectedBlinkPeriodMs = 200;

BleKeyboard keyboard("Deskie Clicker", "JJ", 100);

bool rawButtonPressed = false;
bool stableButtonPressed = false;
bool holdResetTriggered = false;
bool clickPending = false;
bool secondPressStartedInWindow = false;
bool ledOn = false;
uint8_t clickCount = 0;
uint32_t rawChangedAt = 0;
uint32_t pressedAt = 0;
uint32_t firstClickAt = 0;
uint32_t ledChangedAt = 0;

void setLed(bool on) {
  if (on == ledOn) return;
  ledOn = on;
  digitalWrite(kStatusLedPin, on ? kLedOnLevel : kLedOffLevel);
}

void updateStatusLed(uint32_t now) {
  const bool connected = keyboard.isConnected();
  const uint32_t phase = connected ? now % kConnectedLedPeriodMs
                                   : now % kDisconnectedBlinkPeriodMs;
  const bool shouldBeOn = phase < kLedPulseMs;
  setLed(shouldBeOn);
  ledChangedAt = now;
}

void resetPairing() {
  Serial.println("[RESET] Five-second hold detected; clearing BLE bonds.");
  NimBLEDevice::deleteAllBonds();
  Serial.println("[RESET] BLE bonds cleared. Restarting in pairing mode.");
  delay(150);
  ESP.restart();
}

void sendArrow(uint8_t key, const char *label) {
  if (!keyboard.isConnected()) {
    Serial.printf("[INPUT] %s click ignored: no computer connected.\n", label);
    return;
  }
  Serial.printf("[HID] Sending %s arrow (usage=0x%02X).\n", label,
                static_cast<unsigned>(key >= 136 ? key - 136 : key));
  const size_t sent = keyboard.write(key);  // balanced key-down and key-up reports
  Serial.printf("[HID] %s arrow report %s.\n", label,
                sent ? "queued" : "failed");
}

void processButton(uint32_t now) {
  const bool samplePressed = digitalRead(kButtonPin) == LOW;
  if (samplePressed != rawButtonPressed) {
    rawButtonPressed = samplePressed;
    rawChangedAt = now;
  }

  if (rawButtonPressed != stableButtonPressed && now - rawChangedAt >= kDebounceMs) {
    stableButtonPressed = rawButtonPressed;
    if (stableButtonPressed) {
      if (clickPending && now - firstClickAt <= kDoubleClickMs) {
        secondPressStartedInWindow = true;
      } else if (clickPending) {
        clickPending = false;
          sendArrow(KEY_RIGHT_ARROW, "right");
        clickCount = 0;
      }
      pressedAt = now;
      holdResetTriggered = false;
      Serial.printf("[INPUT] Button pressed on GPIO %u.\n", kButtonPin);
    } else {
      Serial.println("[INPUT] Button released.");
      if (!holdResetTriggered) {
        if (secondPressStartedInWindow) {
          clickPending = false;
          secondPressStartedInWindow = false;
          clickCount = 0;
          sendArrow(KEY_LEFT_ARROW, "left");
        } else if (!clickPending) {
          clickPending = true;
          clickCount = 1;
          firstClickAt = now;
        }
      }
    }
  }

  if (stableButtonPressed && !holdResetTriggered && now - pressedAt >= kLongPressMs) {
    holdResetTriggered = true;
    clickPending = false;
    resetPairing();
  }

  if (clickPending && !stableButtonPressed && now - firstClickAt >= kDoubleClickMs) {
    clickPending = false;
    if (clickCount == 1) sendArrow(KEY_RIGHT_ARROW, "right");
    clickCount = 0;
  }
}
}  // namespace

void setup() {
  pinMode(kButtonPin, INPUT_PULLUP);
  pinMode(kStatusLedPin, OUTPUT);
  digitalWrite(kStatusLedPin, kLedOffLevel);  // LED off for the selected board profile.
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("[BOOT] Deskie BLE Clicker starting.");
  Serial.printf("[BOOT] Button: board pad %u to GND, INPUT_PULLUP.\n", kButtonPin);
  Serial.printf("[BOOT] Status LED: GPIO %u, active %s.\n", kStatusLedPin,
                kStatusLedActiveLow ? "LOW" : "HIGH");
  Serial.println("[BLE] Starting BLE HID advertising as 'Deskie Clicker'.");
  Serial.println("[BLE] Pair it from the computer Bluetooth settings.");
  keyboard.begin();
  Serial.println("[BLE] BLE HID initialized; advertising for a computer.");
  Serial.println("[LED] Rapid blink while disconnected; one short flash every 5 seconds while connected.");
}

void loop() {
  const uint32_t now = millis();
  processButton(now);
  if (now - ledChangedAt >= 20) updateStatusLed(now);

  static uint32_t lastStatusLogAt = 0;
  static bool lastConnected = false;
  const bool connected = keyboard.isConnected();
  if (connected != lastConnected) {
    Serial.println(connected ? "[BLE] Computer connected." : "[BLE] Computer disconnected; advertising remains available.");
    lastConnected = connected;
  }
  if (now - lastStatusLogAt >= 5000) {
    Serial.printf("[STATUS] name=Deskie Clicker connected=%s\n",
                  connected ? "yes" : "no");
    lastStatusLogAt = now;
  }
}
