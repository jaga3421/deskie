#include "wifi_portal.h"

#include <DNSServer.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <cstring>
#include <cstdlib>
#include <esp_system.h>
#include <esp_wifi.h>
#include <time.h>

#include "portal_page.h"
#include "settings_page.h"
#include "wifi_network_store.h"
#include "wifi_portal_internal.h"

namespace wifi_portal_internal {

constexpr uint32_t kPortalHeartbeatMs = 5000;
constexpr uint32_t kIpLocationRetryMs = 60000;
const char kSetupSsid[] = "Deskie";
constexpr char kPreferencesNamespace[] = "deskie";

WebServer server(80);
DNSServer dnsServer;
Preferences preferences;
SavedNetwork attemptQueue[kMaxSavedNetworks];
uint8_t attemptQueueCount = 0;
bool autoConnect = true;
uint8_t screenDurationSeconds = 10;
uint8_t settingsQrDurationSeconds = 5;
bool setupApActive = false;
bool serverStarted = false;
bool connectionAttemptActive = false;
bool restartPending = false;
uint32_t restartAt = 0;
bool portalShutdownPending = false;
uint32_t portalShutdownAt = 0;
uint8_t currentAttemptIndex = 0;
uint32_t attemptStartedAt = 0;
String setupPassword;
String lastConnectionError;
uint32_t lastPortalHeartbeatAt = 0;
uint32_t lastProbeLoggedAt = 0;
uint8_t lastProbeMac[6] = {};
bool hasLoggedProbeMac = false;
bool timeSyncStarted = false;
bool settingsPortalMode = false;
String explicitLocation;
String greetingName = "Friend";
bool showEyes = true;
bool showIndoorScreen = true;
bool showWeatherScreen = true;
bool showForecastScreen = true;
String ipDerivedLocation;
float ipLatitude = 0.0f;
float ipLongitude = 0.0f;
bool hasIpCoordinates = false;
uint32_t lastIpLocationLookupAt = 0;
bool stationWasConnected = false;

bool getLocalDateTime(String &timeText, String &dateText) {
  const time_t now = time(nullptr);
  if (now < 1700000000) return false;
  struct tm localTime = {};
  if (localtime_r(&now, &localTime) == nullptr) return false;
  char timeBuffer[16] = {};
  char dateBuffer[24] = {};
  strftime(timeBuffer, sizeof(timeBuffer), "%I:%M:%S %p", &localTime);
  strftime(dateBuffer, sizeof(dateBuffer), "%a, %d %b %Y", &localTime);
  timeText = timeBuffer;
  dateText = dateBuffer;
  return true;
}

void startTimeSync() {
  if (timeSyncStarted) return;
  timeSyncStarted = true;
  configTzTime("IST-5:30", "pool.ntp.org", "time.google.com");
  Serial.println("[time] ntp_sync_started timezone=Asia/Kolkata servers=pool.ntp.org,time.google.com");
}

String extractJsonString(const String &json, const char *key) {
  const String marker = String("\"") + key + "\":\"";
  int start = json.indexOf(marker);
  if (start < 0) return String();
  start += marker.length();
  const int end = json.indexOf('"', start);
  return end < 0 ? String() : json.substring(start, end);
}

void lookupIpLocation() {
  if (hasIpCoordinates || explicitLocation.length() || WiFi.status() != WL_CONNECTED) return;
  const uint32_t now = millis();
  if (lastIpLocationLookupAt && now - lastIpLocationLookupAt < kIpLocationRetryMs) return;
  lastIpLocationLookupAt = now;
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(4500);
  Serial.println("[location] fallback_lookup_started provider=ip-api.com reason=no_manual_location");
  if (!http.begin(client, "http://ip-api.com/json/?fields=status,city,regionName,country,lat,lon")) {
    Serial.println("[location] fallback_lookup_failed reason=http_begin");
    return;
  }
  const int code = http.GET();
  if (code == HTTP_CODE_OK) {
    JsonDocument doc;
    const DeserializationError parseError = deserializeJson(doc, http.getStream());
    const String status = doc["status"] | "";
    const String city = doc["city"] | "";
    const String region = doc["regionName"] | "";
    const String country = doc["country"] | "";
    if (status == "success") {
      ipDerivedLocation = city;
      if (!region.isEmpty() && region != city) { if (!ipDerivedLocation.isEmpty()) ipDerivedLocation += ", "; ipDerivedLocation += region; }
      if (!country.isEmpty()) { if (!ipDerivedLocation.isEmpty()) ipDerivedLocation += ", "; ipDerivedLocation += country; }
      if (!parseError && doc["lat"].is<float>() && doc["lon"].is<float>()) {
        ipLatitude = doc["lat"].as<float>();
        ipLongitude = doc["lon"].as<float>();
        hasIpCoordinates = true;
      }
      Serial.printf("[location] fallback_lookup_success location=\"%s\" latitude=%.4f longitude=%.4f precision=approximate_ip\n",
                    ipDerivedLocation.c_str(), ipLatitude, ipLongitude);
    } else {
      Serial.printf("[location] fallback_lookup_failed reason=provider_status status=%s\n", status.c_str());
    }
  } else {
    Serial.printf("[location] fallback_lookup_failed http_status=%d\n", code);
  }
  http.end();
}

void loadPreferences() {
  autoConnect = preferences.getBool("auto", true);
  explicitLocation = preferences.getString("location", "");
  greetingName = preferences.getString("greetName", "Friend");
  screenDurationSeconds = preferences.getUChar("screenSec", 10);
  settingsQrDurationSeconds = preferences.getUChar("qrSec", 5);
  showEyes = preferences.getBool("showEyes", true);
  showIndoorScreen = preferences.getBool("screenIndoor", true);
  showWeatherScreen = preferences.getBool("screenWeather", true);
  showForecastScreen = preferences.getBool("screenForecast", true);
  if (greetingName.isEmpty()) greetingName = "Friend";
  if (greetingName.length() > 16) greetingName = greetingName.substring(0, 16);
  if (screenDurationSeconds < 5 || screenDurationSeconds > 120) screenDurationSeconds = 10;
  if (settingsQrDurationSeconds < 3 || settingsQrDurationSeconds > 30) settingsQrDurationSeconds = 5;

  Serial.printf("[settings] loaded auto_connect=%s screen_duration_s=%u qr_duration_s=%u eyes=%s indoor=%s weather=%s forecast=%s greeting_name=\"%s\"\n",
                autoConnect ? "true" : "false", screenDurationSeconds,
                settingsQrDurationSeconds, showEyes ? "on" : "off",
                showIndoorScreen ? "on" : "off", showWeatherScreen ? "on" : "off",
                showForecastScreen ? "on" : "off", greetingName.c_str());
}


}  // namespace wifi_portal_internal

using namespace wifi_portal_internal;

void wifiPortalBegin() {
  preferences.begin(kPreferencesNamespace, false);
  wifiNetworkStoreBegin(preferences);
  loadPreferences();

  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);

  if (autoConnect && wifiNetworkCount() > 0) {
    Serial.println("[wifi] boot_autoconnect enabled; trying saved networks before starting portal");
    beginConnectionSequence();
  } else if (!autoConnect) {
    Serial.println("[wifi] boot_autoconnect disabled; starting setup portal");
    startSetupAccessPoint();
    if (setupApActive) startHttpServer();
  } else {
    Serial.println("[wifi] no_saved_networks; starting setup portal");
    startSetupAccessPoint();
    if (setupApActive) startHttpServer();
  }
}

void wifiPortalStartSettings() {
  settingsPortalMode = true;
  const bool stationConnected = WiFi.status() == WL_CONNECTED;
  if (!stationConnected && !setupApActive) startSetupAccessPoint();
  if ((stationConnected || setupApActive) && !serverStarted) startHttpServer();
  Serial.printf("[settings-portal] requested mode=%s ap=%s http=%s station=%s address=%s page=preferences_only\n",
                stationConnected ? "local_wifi" : "setup_ap",
                setupApActive ? "up" : "down", serverStarted ? "up" : "down",
                stationConnected ? "connected" : "disconnected",
                stationConnected ? WiFi.localIP().toString().c_str()
                                 : setupApActive ? WiFi.softAPIP().toString().c_str() : "-");
}

void wifiPortalStopSettings() {
  // Keep serving the preferences page at its local URL after the QR leaves the OLED.
  Serial.printf("[settings-portal] qr_closed http_kept=%s page=preferences reason=local_preferences_remain_available\n",
                serverStarted ? "true" : "false");
}

void wifiPortalLoop() {
  if (setupApActive) {
    dnsServer.processNextRequest();
  }
  if (serverStarted) {
    server.handleClient();
  }
  if (restartPending && static_cast<int32_t>(millis() - restartAt) >= 0) {
    restartPending = false;
    Serial.printf("[system] saved_wifi_clear_restart saved=%u station_connected=%s\n",
                  wifiNetworkCount(), WiFi.status() == WL_CONNECTED ? "yes" : "no");
    if (serverStarted) {
      server.stop();
      serverStarted = false;
    }
    dnsServer.stop();
    WiFi.setAutoReconnect(false);
    const bool stationDisconnected = WiFi.disconnect(true, true);
    const bool radioStopped = WiFi.mode(WIFI_OFF);
    Serial.printf("[system] saved_wifi_clear_disconnected result=%s radio_off=%s\n",
                  stationDisconnected ? "ok" : "failed",
                  radioStopped ? "yes" : "no");
    delay(200);
    Serial.println("[system] restarting_into_setup_mode");
    ESP.restart();
  }
  handleConnectionAttempt();
  const bool stationConnected = WiFi.status() == WL_CONNECTED;
  if (stationConnected) {
    stationWasConnected = true;
    lookupIpLocation();
  } else if (stationWasConnected) {
    stationWasConnected = false;
    portalShutdownPending = false;
    settingsPortalMode = false;
    lastConnectionError = "Wi-Fi disconnected; reconnecting";
    Serial.printf("[wifi] station_lost auto_connect=%s saved=%u attempt_active=%s\n",
                  autoConnect ? "true" : "false", wifiNetworkCount(),
                  connectionAttemptActive ? "yes" : "no");
    if (autoConnect && wifiNetworkCount() && !connectionAttemptActive) {
      beginConnectionSequence();
    } else if (!connectionAttemptActive) {
      if (!setupApActive) startSetupAccessPoint();
      if (setupApActive && !serverStarted) startHttpServer();
    }
  }

  const uint32_t now = millis();
  if (portalShutdownPending && WiFi.status() != WL_CONNECTED) {
    portalShutdownPending = false;
    lastConnectionError = "Wi-Fi disconnected; setup portal remains available";
    Serial.println("[portal] shutdown_cancelled reason=station_disconnected");
  }
  if (portalShutdownPending && static_cast<int32_t>(now - portalShutdownAt) >= 0) {
    stopSetupPortal();
  }
  if (now - lastPortalHeartbeatAt >= kPortalHeartbeatMs) {
    lastPortalHeartbeatAt = now;
    Serial.printf("[portal] heartbeat ap=%s ssid=\"%s\" channel=%u ip=%s clients=%u http=%s wifi_mode=%d station=%s connecting=%s saved=%u\n",
                  setupApActive ? "up" : "down", kSetupSsid,
                  static_cast<unsigned>(WiFi.channel()),
                  setupApActive ? WiFi.softAPIP().toString().c_str() : "-",
                  static_cast<unsigned>(WiFi.softAPgetStationNum()),
                  serverStarted ? "up" : "down",
                  static_cast<int>(WiFi.getMode()),
                  WiFi.status() == WL_CONNECTED ? "connected" : "disconnected",
                  connectionAttemptActive ? "yes" : "no", wifiNetworkCount());
    if (setupApActive) {
      logAccessPointState();
    }
  }
}

bool wifiPortalStationConnected() {
  return WiFi.status() == WL_CONNECTED;
}

bool wifiPortalStationConnecting() {
  return connectionAttemptActive;
}

bool wifiPortalSetupApActive() {
  return setupApActive;
}

String wifiPortalSetupSsid() {
  return String(kSetupSsid);
}

String wifiPortalSetupPassword() {
  return setupPassword;
}

String wifiPortalQrPayload() {
  if (setupPassword.isEmpty()) {
    return String("WIFI:T:nopass;S:") + kSetupSsid + ";;";
  }
  return String("WIFI:T:WPA;S:") + kSetupSsid + ";P:" + setupPassword + ";;";
}

String wifiPortalStationSsid() {
  return WiFi.status() == WL_CONNECTED ? WiFi.SSID() : String();
}

String wifiPortalStationIp() {
  if (WiFi.status() == WL_CONNECTED) {
    return WiFi.localIP().toString();
  }
  if (setupApActive) {
    return WiFi.softAPIP().toString();
  }
  return String();
}

String wifiPortalLocalTime() {
  String timeText;
  String dateText;
  if (!getLocalDateTime(timeText, dateText)) return String("--:--");
  struct tm localTime = {};
  const time_t now = time(nullptr);
  if (localtime_r(&now, &localTime) == nullptr) return timeText.substring(0, 5);
  char buffer[9] = {};
  strftime(buffer, sizeof(buffer), "%I:%M %p", &localTime);
  return String(buffer);
}

String wifiPortalLocalDate() {
  String timeText;
  String dateText;
  return getLocalDateTime(timeText, dateText) ? dateText : String("Syncing date...");
}

String wifiPortalLocalSeconds() {
  const time_t now = time(nullptr);
  if (now < 1700000000) return String("--");
  struct tm localTime = {};
  if (localtime_r(&now, &localTime) == nullptr) return String("--");
  char buffer[3] = {};
  strftime(buffer, sizeof(buffer), "%S", &localTime);
  return String(buffer);
}

bool wifiPortalTimeReady() {
  const time_t now = time(nullptr);
  return now >= 1700000000;
}

bool wifiPortalSettingsActive() { return settingsPortalMode && serverStarted; }
uint32_t wifiPortalScreenDurationMs() { return static_cast<uint32_t>(screenDurationSeconds) * 1000UL; }
uint32_t wifiPortalSettingsQrDurationMs() { return static_cast<uint32_t>(settingsQrDurationSeconds) * 1000UL; }
bool wifiPortalEyesEnabled() { return showEyes; }
bool wifiPortalIndoorScreenEnabled() { return showIndoorScreen; }
bool wifiPortalWeatherScreenEnabled() { return showWeatherScreen; }
bool wifiPortalForecastScreenEnabled() { return showForecastScreen; }
String wifiPortalGreetingName() { return greetingName; }
String wifiPortalDisplayLocation() {
  if (!explicitLocation.isEmpty()) return explicitLocation;
  return ipDerivedLocation.isEmpty() ? String("Locating…") : ipDerivedLocation;
}
String wifiPortalManualLocation() { return explicitLocation; }
bool wifiPortalIpCoordinates(float &latitude, float &longitude) {
  if (!hasIpCoordinates) return false;
  latitude = ipLatitude;
  longitude = ipLongitude;
  return true;
}
