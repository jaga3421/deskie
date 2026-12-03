#include "wifi_portal_internal.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <cstdlib>
#include <esp_system.h>
#include <esp_wifi.h>
#include <cstring>

#include "portal_page.h"
#include "settings_page.h"

namespace wifi_portal_internal {
constexpr uint32_t kConnectionTimeoutMs = 10000;
constexpr uint32_t kPortalShutdownGraceMs = 8000;

void startConnectionAttempt(uint8_t index) {
  if (index >= attemptQueueCount) {
    connectionAttemptActive = false;
    lastConnectionError = "No saved network connected";
    Serial.println("[wifi] all_saved_network_attempts_failed; starting_setup_portal");
    settingsPortalMode = false;
    if (!setupApActive) startSetupAccessPoint();
    if (setupApActive && !serverStarted) startHttpServer();
    return;
  }

  currentAttemptIndex = index;
  attemptStartedAt = millis();
  connectionAttemptActive = true;
  const SavedNetwork attempt = attemptQueue[index];
  // Persist the most recently tried network as first priority for the next boot.
  wifiNetworkSaveAtFront(attempt.ssid, attempt.password);
  const wifi_mode_t stationMode = setupApActive ? WIFI_AP_STA : WIFI_STA;
  const bool modeReady = WiFi.mode(stationMode);
  Serial.printf("[wifi] station_mode=%s result=%s before_connect=true\n",
                stationMode == WIFI_AP_STA ? "AP_STA" : "STA",
                modeReady ? "ok" : "failed");
  const bool txPowerReady = WiFi.setTxPower(WIFI_POWER_8_5dBm);
  Serial.printf("[wifi] tx_power=%s requested_dbm=8.5 before_connect=true\n",
                txPowerReady ? "set" : "failed");
  WiFi.disconnect(false, false);
  delay(40);
  Serial.printf("[wifi] try index=%u/%u ssid=\"%s\" timeout_ms=%lu\n",
                index + 1, attemptQueueCount, attempt.ssid.c_str(),
                static_cast<unsigned long>(kConnectionTimeoutMs));
  WiFi.begin(attempt.ssid.c_str(), attempt.password.c_str());
}



void beginConnectionSequence() {
  lastConnectionError = "";
  attemptQueueCount = wifiNetworkCount();
  for (uint8_t i = 0; i < attemptQueueCount; ++i) {
    attemptQueue[i] = wifiNetworkAt(i);
  }
  startConnectionAttempt(0);
}



void handleConnectionAttempt() {
  if (!connectionAttemptActive) {
    return;
  }

  if (WiFi.status() == WL_CONNECTED) {
    const String connectedSsid = WiFi.SSID();
    const String connectedIp = WiFi.localIP().toString();
    const String password = attemptQueue[currentAttemptIndex].password;
    Serial.printf("[wifi] connected ssid=\"%s\" ip=%s rssi=%ld\n",
                  connectedSsid.c_str(), connectedIp.c_str(),
                  static_cast<long>(WiFi.RSSI()));
    startTimeSync();
    wifiNetworkSaveAtFront(connectedSsid, password);
    connectionAttemptActive = false;
    lastConnectionError = "";
    if (setupApActive) {
      portalShutdownPending = true;
      portalShutdownAt = millis() + kPortalShutdownGraceMs;
      Serial.printf("[portal] station_connected; shutdown_scheduled grace_ms=%lu\n",
                    static_cast<unsigned long>(kPortalShutdownGraceMs));
    }
    return;
  }

  if (millis() - attemptStartedAt < kConnectionTimeoutMs) {
    return;
  }

  Serial.printf("[wifi] timeout ssid=\"%s\" status=%d\n",
                attemptQueue[currentAttemptIndex].ssid.c_str(),
                static_cast<int>(WiFi.status()));
  lastConnectionError = "Could not connect to a saved network";
  startConnectionAttempt(currentAttemptIndex + 1);
}


}  // namespace wifi_portal_internal
