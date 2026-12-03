#include "wifi_portal.h"

#include <DNSServer.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <cstring>
#include <esp_system.h>
#include <esp_wifi.h>
#include <time.h>

#include "portal_page.h"

namespace {

constexpr uint8_t kMaxSavedNetworks = 3;
constexpr uint32_t kConnectionTimeoutMs = 10000;
constexpr uint32_t kPortalShutdownGraceMs = 8000;
constexpr uint32_t kPortalHeartbeatMs = 5000;
constexpr uint8_t kDnsPort = 53;
constexpr char kSetupSsid[] = "Deskie";
constexpr char kPreferencesNamespace[] = "deskie";

struct SavedNetwork {
  String ssid;
  String password;
};

WebServer server(80);
DNSServer dnsServer;
Preferences preferences;
SavedNetwork savedNetworks[kMaxSavedNetworks];
SavedNetwork attemptQueue[kMaxSavedNetworks];
uint8_t savedNetworkCount = 0;
uint8_t attemptQueueCount = 0;
bool autoConnect = true;
uint8_t focusMinutes = 25;
uint8_t breakMinutes = 5;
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
bool autoScroll = false;
uint16_t eyeIdleSeconds = 600;
bool showWeatherScreen = true;
bool showForecastScreen = true;
bool showFocusScreen = true;
String ipDerivedLocation;
float ipLatitude = 0.0f;
float ipLongitude = 0.0f;
bool hasIpCoordinates = false;
bool locationLookupAttempted = false;

void startSetupAccessPoint();
void startHttpServer();
void sendSettingsPage();

void stopSetupPortal() {
  if (serverStarted) {
    server.stop();
    serverStarted = false;
    Serial.println("[http] server_stopped station_connected=true");
  }
  dnsServer.stop();
  const bool apStopped = WiFi.softAPdisconnect(true);
  setupApActive = false;
  portalShutdownPending = false;
  const bool modeReady = WiFi.mode(WIFI_STA);
  Serial.printf("[portal] stopped result=%s wifi_mode_sta=%s reason=station_connected\n",
                apStopped ? "ok" : "failed", modeReady ? "ok" : "failed");
}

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
  if (locationLookupAttempted || explicitLocation.length() || WiFi.status() != WL_CONNECTED) return;
  locationLookupAttempted = true;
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

String jsonEscape(const String &value) {
  String escaped;
  escaped.reserve(value.length() + 8);
  for (size_t i = 0; i < value.length(); ++i) {
    const uint8_t c = static_cast<uint8_t>(value[i]);
    if (c == '"' || c == '\\') {
      escaped += '\\';
      escaped += static_cast<char>(c);
    } else if (c == '\n') {
      escaped += "\\n";
    } else if (c == '\r') {
      escaped += "\\r";
    } else if (c >= 0x20) {
      escaped += static_cast<char>(c);
    }
  }
  return escaped;
}

String makeSetupPassword() {
  constexpr char kAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  constexpr size_t kAlphabetLength = sizeof(kAlphabet) - 1;
  String password;
  password.reserve(8);
  for (uint8_t i = 0; i < 8; ++i) {
    password += kAlphabet[esp_random() % kAlphabetLength];
  }
  return password;
}

void persistNetworkList() {
  preferences.putUChar("count", savedNetworkCount);
  for (uint8_t i = 0; i < kMaxSavedNetworks; ++i) {
    const String ssidKey = String("ssid") + i;
    const String passwordKey = String("pass") + i;
    if (i < savedNetworkCount) {
      preferences.putString(ssidKey.c_str(), savedNetworks[i].ssid);
      preferences.putString(passwordKey.c_str(), savedNetworks[i].password);
    } else {
      if (preferences.isKey(ssidKey.c_str())) preferences.remove(ssidKey.c_str());
      if (preferences.isKey(passwordKey.c_str())) preferences.remove(passwordKey.c_str());
    }
  }
}

void loadPreferences() {
  savedNetworkCount = preferences.getUChar("count", 0);
  if (savedNetworkCount > kMaxSavedNetworks) {
    Serial.printf("[store] invalid_network_count=%u; clamping_to=%u\n",
                  savedNetworkCount, kMaxSavedNetworks);
    savedNetworkCount = kMaxSavedNetworks;
  }

  for (uint8_t i = 0; i < savedNetworkCount; ++i) {
    const String ssidKey = String("ssid") + i;
    const String passwordKey = String("pass") + i;
    savedNetworks[i].ssid = preferences.getString(ssidKey.c_str(), "");
    savedNetworks[i].password = preferences.getString(passwordKey.c_str(), "");
    if (savedNetworks[i].ssid.isEmpty()) {
      Serial.printf("[store] skipped_empty_ssid slot=%u\n", i);
      savedNetworks[i] = SavedNetwork();
    }
  }

  autoConnect = preferences.getBool("auto", true);
  focusMinutes = preferences.getUChar("focus", 25);
  breakMinutes = preferences.getUChar("break", 5);
  explicitLocation = preferences.getString("location", "");
  autoScroll = preferences.getBool("scroll", false);
  eyeIdleSeconds = 600;
  preferences.putUShort("eyeIdle", eyeIdleSeconds);
  showWeatherScreen = preferences.getBool("screenWeather", true);
  showForecastScreen = preferences.getBool("screenForecast", true);
  showFocusScreen = preferences.getBool("screenFocus", true);
  if (focusMinutes < 1 || focusMinutes > 120) focusMinutes = 25;
  if (breakMinutes < 1 || breakMinutes > 60) breakMinutes = 5;

  Serial.printf("[store] loaded_networks=%u auto_connect=%s focus_min=%u break_min=%u\n",
                savedNetworkCount, autoConnect ? "true" : "false",
                focusMinutes, breakMinutes);
  for (uint8_t i = 0; i < savedNetworkCount; ++i) {
    Serial.printf("[store] network_order=%u ssid=\"%s\"\n",
                  i + 1, savedNetworks[i].ssid.c_str());
  }
}

void storeNetworkAtFront(const String &ssid, const String &password) {
  bool alreadySaved = false;
  for (uint8_t i = 0; i < savedNetworkCount; ++i) {
    if (savedNetworks[i].ssid == ssid) {
      alreadySaved = true;
      break;
    }
  }

  const String evictedSsid = (!alreadySaved && savedNetworkCount == kMaxSavedNetworks)
                                ? savedNetworks[kMaxSavedNetworks - 1].ssid
                                : String();
  SavedNetwork reordered[kMaxSavedNetworks];
  reordered[0].ssid = ssid;
  reordered[0].password = password;
  uint8_t nextIndex = 1;

  for (uint8_t i = 0; i < savedNetworkCount && nextIndex < kMaxSavedNetworks; ++i) {
    if (savedNetworks[i].ssid == ssid) {
      continue;
    }
    reordered[nextIndex++] = savedNetworks[i];
  }

  for (uint8_t i = 0; i < kMaxSavedNetworks; ++i) {
    savedNetworks[i] = reordered[i];
  }
  if (!alreadySaved && savedNetworkCount < kMaxSavedNetworks) {
    ++savedNetworkCount;
  }

  persistNetworkList();
  if (!evictedSsid.isEmpty()) {
    Serial.printf("[store] evicted_least_recent_network ssid=\"%s\"\n",
                  evictedSsid.c_str());
  }
  Serial.printf("[store] network_saved ssid=\"%s\" count=%u priority=1\n",
                ssid.c_str(), savedNetworkCount);
}

void startConnectionAttempt(uint8_t index) {
  if (index >= attemptQueueCount) {
    connectionAttemptActive = false;
    lastConnectionError = "No saved network connected";
    Serial.println("[wifi] all_saved_network_attempts_failed; starting_setup_portal");
    if (!setupApActive) {
      startSetupAccessPoint();
      if (setupApActive) startHttpServer();
    }
    return;
  }

  currentAttemptIndex = index;
  attemptStartedAt = millis();
  connectionAttemptActive = true;
  const SavedNetwork attempt = attemptQueue[index];
  // Persist the most recently tried network as first priority for the next boot.
  storeNetworkAtFront(attempt.ssid, attempt.password);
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
  attemptQueueCount = savedNetworkCount;
  for (uint8_t i = 0; i < attemptQueueCount; ++i) {
    attemptQueue[i] = savedNetworks[i];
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
    storeNetworkAtFront(connectedSsid, password);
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

void sendPortalPage() {
  Serial.printf("[http] page_requested uri=%s method=%s\n",
                server.uri().c_str(),
                server.method() == HTTP_GET ? "GET" : "POST");
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", kPortalPage);
}

void handleScan() {
  Serial.println("[http] scan_requested");
  const int16_t found = WiFi.scanNetworks(false, true);
  if (found < 0) {
    Serial.printf("[wifi] scan_failed code=%d\n", found);
    server.send(503, "application/json", "{\"ok\":false,\"error\":\"Wi-Fi scan failed. Try again.\"}");
    return;
  }

  String response = "{\"ok\":true,\"networks\":[";
  bool first = true;
  for (int16_t i = 0; i < found; ++i) {
    const String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) {
      continue;
    }

    bool duplicate = false;
    for (int16_t previous = 0; previous < i; ++previous) {
      if (WiFi.SSID(previous) == ssid) {
        duplicate = true;
        break;
      }
    }
    if (duplicate) {
      continue;
    }

    if (!first) response += ',';
    first = false;
    response += "{\"ssid\":\"" + jsonEscape(ssid) + "\",\"rssi\":";
    response += String(WiFi.RSSI(i));
    response += ",\"secure\":";
    response += (WiFi.encryptionType(i) == WIFI_AUTH_OPEN) ? "false}" : "true}";
  }
  response += "]}";
  Serial.printf("[wifi] scan_complete visible_count=%d response_bytes=%u\n",
                found, static_cast<unsigned>(response.length()));
  WiFi.scanDelete();
  server.send(200, "application/json", response);
}

void handleConnect() {
  const String ssid = server.arg("ssid");
  const String password = server.arg("password");
  if (ssid.isEmpty() || ssid.length() > 32) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Choose a Wi-Fi network with a valid name.\"}");
    return;
  }
  if (!password.isEmpty() && password.length() < 8) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Wi-Fi passwords must be at least 8 characters, or blank for an open network.\"}");
    return;
  }
  if (password.length() > 64) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Wi-Fi password is too long.\"}");
    return;
  }

  Serial.printf("[http] credentials_received ssid=\"%s\" password_length=%u (password_not_logged)\n",
                ssid.c_str(), static_cast<unsigned>(password.length()));
  storeNetworkAtFront(ssid, password);
  beginConnectionSequence();
  server.send(200, "application/json",
              "{\"ok\":true,\"message\":\"Saved on Deskie. Trying this network first, then your other saved networks.\"}");
}

void handleForgetNetworks() {
  const uint8_t removedCount = savedNetworkCount;
  for (uint8_t i = 0; i < kMaxSavedNetworks; ++i) {
    const String ssidKey = String("ssid") + i;
    const String passwordKey = String("pass") + i;
    if (preferences.isKey(ssidKey.c_str())) preferences.remove(ssidKey.c_str());
    if (preferences.isKey(passwordKey.c_str())) preferences.remove(passwordKey.c_str());
    savedNetworks[i] = SavedNetwork();
    attemptQueue[i] = SavedNetwork();
  }
  savedNetworkCount = 0;
  attemptQueueCount = 0;
  connectionAttemptActive = false;
  preferences.putUChar("count", 0);
  Serial.printf("[store] saved_networks_cleared removed=%u auto_connect_preference=%s\n",
                removedCount, autoConnect ? "preserved" : "disabled");
  server.send(200, "application/json", "{\"ok\":true,\"message\":\"Saved Wi-Fi cleared; restarting in setup mode.\"}");
  restartPending = true;
  restartAt = millis() + 900;
}

void handleStatus() {
  const bool connected = WiFi.status() == WL_CONNECTED;
  String response = "{\"connected\":";
  response += connected ? "true" : "false";
  response += ",\"ssid\":\"" + jsonEscape(connected ? WiFi.SSID() : String()) + "\"";
  response += ",\"ip\":\"" + jsonEscape(connected ? WiFi.localIP().toString() : String()) + "\"";
  response += ",\"portal\":";
  response += setupApActive ? "true" : "false";
  response += ",\"connecting\":";
  response += connectionAttemptActive ? "true" : "false";
  response += ",\"savedCount\":" + String(savedNetworkCount);
  response += ",\"setupSsid\":\"" + String(kSetupSsid) + "\"";
  response += ",\"lastError\":\"" + jsonEscape(lastConnectionError) + "\"}";
  String localTime;
  String localDate;
  const bool timeReady = connected && getLocalDateTime(localTime, localDate);
  response.remove(response.length() - 1);
  response += ",\"timeReady\":";
  response += timeReady ? "true" : "false";
  response += ",\"time\":\"" + jsonEscape(localTime) + "\"";
  response += ",\"date\":\"" + jsonEscape(localDate) + "\"}";
  server.send(200, "application/json", response);
}

void handleSavedNetworks() {
  String response = "{\"count\":" + String(savedNetworkCount) + ",\"networks\":[";
  for (uint8_t i = 0; i < savedNetworkCount; ++i) {
    if (i > 0) response += ',';
    response += "{\"ssid\":\"" + jsonEscape(savedNetworks[i].ssid) + "\"}";
  }
  response += "]}";
  server.send(200, "application/json", response);
}

void handleGetSettings() {
  String response = "{\"autoConnect\":";
  response += autoConnect ? "true" : "false";
  response += ",\"focusMinutes\":" + String(focusMinutes);
  response += ",\"breakMinutes\":" + String(breakMinutes);
  response += ",\"location\":\"" + jsonEscape(explicitLocation) + "\"";
  response += ",\"autoScroll\":" + String(autoScroll ? "true" : "false");
  response += ",\"eyeIdleSeconds\":" + String(eyeIdleSeconds) + "}";
  response.remove(response.length() - 1);
  response += ",\"showWeather\":" + String(showWeatherScreen ? "true" : "false");
  response += ",\"showForecast\":" + String(showForecastScreen ? "true" : "false");
  response += ",\"showFocus\":" + String(showFocusScreen ? "true" : "false") + "}";
  server.send(200, "application/json", response);
}

void handleSaveSettings() {
  if (server.hasArg("autoConnect")) {
    autoConnect = server.arg("autoConnect") == "1";
  }
  if (server.hasArg("focusMinutes")) {
    const int value = server.arg("focusMinutes").toInt();
    if (value < 1 || value > 120) {
      server.send(400, "application/json", "{\"ok\":false,\"error\":\"Focus duration must be 1 to 120 minutes.\"}");
      return;
    }
    focusMinutes = static_cast<uint8_t>(value);
  }
  if (server.hasArg("breakMinutes")) {
    const int value = server.arg("breakMinutes").toInt();
    if (value < 1 || value > 60) {
      server.send(400, "application/json", "{\"ok\":false,\"error\":\"Break duration must be 1 to 60 minutes.\"}");
      return;
    }
    breakMinutes = static_cast<uint8_t>(value);
  }
  if (server.hasArg("location")) {
    explicitLocation = server.arg("location").substring(0, 64);
    explicitLocation.trim();
  }
  if (server.hasArg("autoScroll")) autoScroll = server.arg("autoScroll") == "1";
  if (server.hasArg("showWeather")) showWeatherScreen = server.arg("showWeather") == "1";
  if (server.hasArg("showForecast")) showForecastScreen = server.arg("showForecast") == "1";
  if (server.hasArg("showFocus")) showFocusScreen = server.arg("showFocus") == "1";
  eyeIdleSeconds = 600;

  preferences.putBool("auto", autoConnect);
  preferences.putUChar("focus", focusMinutes);
  preferences.putUChar("break", breakMinutes);
  preferences.putString("location", explicitLocation);
  preferences.putBool("scroll", autoScroll);
  preferences.putUShort("eyeIdle", eyeIdleSeconds);
  preferences.putBool("screenWeather", showWeatherScreen);
  preferences.putBool("screenForecast", showForecastScreen);
  preferences.putBool("screenFocus", showFocusScreen);
  Serial.printf("[settings] saved screens=weather:%s,forecast:%s,focus:%s auto_connect=%s focus_min=%u break_min=%u location=%s auto_scroll=%s eye_idle_s=%u\n",
                showWeatherScreen ? "on" : "off", showForecastScreen ? "on" : "off",
                showFocusScreen ? "on" : "off",
                autoConnect ? "true" : "false", focusMinutes, breakMinutes,
                explicitLocation.isEmpty() ? "ip_fallback" : explicitLocation.c_str(),
                autoScroll ? "true" : "false", eyeIdleSeconds);
  server.send(200, "application/json", "{\"ok\":true}");
}

void startHttpServer() {
  server.on("/", HTTP_GET, []() { settingsPortalMode ? sendSettingsPage() : sendPortalPage(); });
  server.on("/index.html", HTTP_GET, []() { settingsPortalMode ? sendSettingsPage() : sendPortalPage(); });
  server.on("/api/scan", HTTP_GET, handleScan);
  server.on("/api/connect", HTTP_POST, handleConnect);
  server.on("/api/forget", HTTP_POST, handleForgetNetworks);
  server.on("/api/forget-one", HTTP_POST, []() {
    const String target = server.arg("ssid");
    int found = -1;
    for (uint8_t i = 0; i < savedNetworkCount; ++i) if (savedNetworks[i].ssid == target) found = i;
    if (found < 0) { server.send(404, "application/json", "{\"ok\":false}"); return; }
    for (uint8_t i = found; i + 1 < savedNetworkCount; ++i) savedNetworks[i] = savedNetworks[i + 1];
    if (savedNetworkCount) --savedNetworkCount;
    savedNetworks[savedNetworkCount] = SavedNetwork();
    persistNetworkList();
    Serial.printf("[store] saved_network_removed ssid=\"%s\" remaining=%u\n", target.c_str(), savedNetworkCount);
    server.send(200, "application/json", "{\"ok\":true}");
  });
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/saved", HTTP_GET, handleSavedNetworks);
  server.on("/api/settings", HTTP_GET, handleGetSettings);
  server.on("/api/settings", HTTP_POST, handleSaveSettings);
  auto portalPage = []() { settingsPortalMode ? sendSettingsPage() : sendPortalPage(); };
  server.on("/generate_204", HTTP_GET, portalPage);
  server.on("/gen_204", HTTP_GET, portalPage);
  server.on("/hotspot-detect.html", HTTP_GET, portalPage);
  server.on("/library/test/success.html", HTTP_GET, portalPage);
  server.on("/connecttest.txt", HTTP_GET, portalPage);
  server.on("/ncsi.txt", HTTP_GET, portalPage);
  server.onNotFound([]() {
    if (setupApActive) {
      server.sendHeader("Location", "http://192.168.4.1/", true);
      server.send(302, "text/plain", "Redirecting to Deskie setup");
    } else {
      settingsPortalMode ? sendSettingsPage() : sendPortalPage();
    }
  });
  server.begin();
  serverStarted = true;
  Serial.println("[http] server_started port=80");
}

void sendSettingsPage() {
  static const char page[] PROGMEM = R"PAGE(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><meta name="theme-color" content="#f2fbf8"><title>Deskie · Preferences</title>
<style>
:root{--ink:#163d38;--muted:#63817b;--aqua:#168f80;--mint:#e1f6f0;--line:#e3efeb;--paper:#fff;--bg:#f2faf8;--danger:#a34545}*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.5 ui-sans-serif,system-ui,-apple-system,"Segoe UI",sans-serif}.wrap{max-width:700px;margin:auto;padding:20px 16px 44px}.brand{display:flex;align-items:center;justify-content:space-between;margin:2px 2px 22px}.logo{display:flex;align-items:center;gap:11px}.bot{width:42px;height:42px;border-radius:14px;background:linear-gradient(145deg,#a7f0df,#45c6ad);display:grid;place-items:center;color:#07584f;box-shadow:0 7px 16px #45c6ad44}.bot svg{width:25px;height:25px}.word{font-weight:800;font-size:20px;letter-spacing:-.5px}.word small{font-size:13px;font-weight:300;color:var(--muted)}.github{display:grid;place-items:center;width:42px;height:42px;border-radius:14px;border:1px solid var(--line);background:#fff;color:var(--ink)}.github svg{width:21px;height:21px;fill:currentColor}.eyebrow{color:var(--aqua);font-size:11px;font-weight:800;text-transform:uppercase;letter-spacing:1.3px}.hero{padding:23px 24px;border-radius:22px;background:linear-gradient(125deg,#dff7f0,#f8fffc 72%);margin-bottom:16px}.hero h1{font-size:25px;line-height:1.15;letter-spacing:-.7px;margin:7px 0}.hero p{margin:0;color:var(--muted)}section{background:var(--paper);border:1px solid var(--line);border-radius:18px;padding:20px;margin:14px 0;box-shadow:0 5px 20px #174a3c08}.section-head{margin-bottom:13px}.section-head h2{font-size:16px;margin:0;letter-spacing:-.2px}.section-head p{font-size:13px;color:var(--muted);margin:3px 0 0}.screen-row{display:flex;align-items:center;gap:12px;padding:12px 0;border-top:1px solid var(--line)}.screen-row:first-of-type{border-top:0}.screen-icon{width:38px;height:38px;background:#ecf8f4;border-radius:12px;display:grid;place-items:center;color:var(--aqua);font-size:17px;flex:none}.screen-copy{flex:1;min-width:0}.screen-copy strong{display:block;font-size:14px}.screen-copy span{display:block;color:var(--muted);font-size:12px;margin-top:1px}.switch{appearance:none;width:44px;height:26px;border-radius:99px;background:#d9e7e3;position:relative;cursor:pointer;transition:.2s;flex:none;margin:0}.switch:before{content:"";position:absolute;width:20px;height:20px;left:3px;top:3px;background:white;border-radius:50%;box-shadow:0 1px 3px #0002;transition:.2s}.switch:checked{background:var(--aqua)}.switch:checked:before{transform:translateX(18px)}.switch:disabled{opacity:.65;cursor:not-allowed}.fixed{font-size:10px;font-weight:750;letter-spacing:.3px;background:#e7f5f1;color:#477c71;border-radius:99px;padding:5px 9px}.fields{display:grid;grid-template-columns:1fr 1fr;gap:13px}.field{display:block;font-weight:650;font-size:13px}.field.full{grid-column:1/-1}.field input[type=text],.field input[type=number]{display:block;width:100%;margin-top:6px;padding:12px 13px;border:1px solid #d8e8e3;border-radius:12px;background:#fff;color:var(--ink);font:inherit;outline:0}.field input:focus{border-color:#51b7a5;box-shadow:0 0 0 3px #168f8019}.help{display:block;color:var(--muted);font-size:12px;font-weight:400;margin-top:5px}.checkrow{display:flex;align-items:center;gap:10px;padding:13px 0;color:var(--ink);font-size:14px}.checkrow input{accent-color:var(--aqua);width:18px;height:18px}.actions{display:flex;gap:10px;align-items:center;margin:16px 0}.primary,.danger{border:0;border-radius:12px;padding:12px 17px;font:700 14px/1.2 ui-sans-serif,system-ui,sans-serif;cursor:pointer}.primary{background:var(--aqua);color:#fff;box-shadow:0 4px 12px #168f8029}.danger{background:#fff1f0;color:var(--danger);border:1px solid #f0d7d5;padding:9px 12px}.status{font-size:13px;color:var(--aqua);min-height:20px}.net{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:12px 0;border-top:1px solid var(--line)}.net strong{font-size:14px;overflow-wrap:anywhere}.empty{color:var(--muted);font-size:13px;padding:12px 0}.danger-wide{margin-top:12px}.foot{text-align:center;color:#829a94;font-size:12px;margin-top:22px}@media(max-width:480px){.wrap{padding:13px 12px 32px}.hero{padding:20px}.fields{grid-template-columns:1fr}.field.full{grid-column:auto}section{padding:17px}.word{font-size:19px}}
</style></head><body><div class="wrap"><header class="brand"><div class="logo"><div class="bot" aria-hidden="true"><svg viewBox="0 0 32 32" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M16 5V2.5M12 2.5h8M6 13v9a5 5 0 0 0 5 5h10a5 5 0 0 0 5-5v-9a5 5 0 0 0-5-5H11a5 5 0 0 0-5 5Z"/><path d="M2.5 15v5M29.5 15v5M12 16h.01M20 16h.01M12 22c2.3 1.8 5.7 1.8 8 0"/></svg></div><div class="word">Deskie <small>by JJ</small></div></div><a class="github" href="https://github.com/jaga3421/deskie" target="_blank" rel="noopener noreferrer" aria-label="Deskie on GitHub"><svg viewBox="0 0 24 24"><path d="M12 .297a12 12 0 0 0-3.797 23.4c.6.113.82-.258.82-.577v-2.234c-3.338.726-4.043-1.416-4.043-1.416-.546-1.387-1.333-1.756-1.333-1.756-1.09-.745.083-.73.083-.73 1.205.085 1.84 1.237 1.84 1.237 1.07 1.834 2.807 1.304 3.492.997.108-.775.418-1.305.762-1.605-2.665-.304-5.467-1.334-5.467-5.93 0-1.31.468-2.38 1.236-3.22-.124-.303-.536-1.524.117-3.176 0 0 1.008-.322 3.3 1.23a11.5 11.5 0 0 1 6.004 0c2.29-1.552 3.297-1.23 3.297-1.23.655 1.652.243 2.873.12 3.176.77.84 1.233 1.91 1.233 3.22 0 4.61-2.807 5.623-5.48 5.92.43.37.814 1.102.814 2.222v3.295c0 .32.216.694.825.576A12.002 12.002 0 0 0 12 .297Z"/></svg></a></header>
<div class="hero"><div class="eyebrow">A little more yours</div><h1>Set up your desk companion</h1><p>Choose the screens and habits that fit your day.</p></div>
<section><div class="section-head"><h2>Your screens</h2><p>Pick what Deskie shows as you cycle through.</p></div>
<div class="screen-row"><div class="screen-icon">◷</div><div class="screen-copy"><strong>Date &amp; time</strong><span>Always available</span></div><input class="switch" type="checkbox" checked disabled aria-label="Date and time always enabled"></div>
<div class="screen-row"><div class="screen-icon">◉</div><div class="screen-copy"><strong>Deskie eyes</strong><span>Always available</span></div><input class="switch" type="checkbox" checked disabled aria-label="Deskie eyes always enabled"></div>
<label class="screen-row"><div class="screen-icon">☀</div><div class="screen-copy"><strong>Weather now</strong><span>Current conditions for your place</span></div><input id="showWeather" class="switch" type="checkbox" aria-label="Show weather now"></label>
<label class="screen-row"><div class="screen-icon">▤</div><div class="screen-copy"><strong>Forecast</strong><span>A quick look at what’s ahead</span></div><input id="showForecast" class="switch" type="checkbox" aria-label="Show forecast"></label>
<label class="screen-row"><div class="screen-icon">◎</div><div class="screen-copy"><strong>Focus</strong><span>A calm timer for focused work</span></div><input id="showFocus" class="switch" type="checkbox" aria-label="Show Focus timer"></label></section>
<section><div class="section-head"><h2>Daily rhythm</h2><p>Keep the timer aligned with your routine.</p></div><div class="fields"><label class="field">Focus session <input id="focus" type="number" min="1" max="120" inputmode="numeric"><span class="help">Minutes · 1 to 120</span></label><label class="field">Short break <input id="break" type="number" min="1" max="60" inputmode="numeric"><span class="help">Minutes · 1 to 60</span></label></div><label class="checkrow"><input id="auto" type="checkbox"> Reconnect to saved Wi-Fi on startup</label><label class="checkrow"><input id="scroll" type="checkbox"> Cycle through enabled screens automatically</label><p class="help">Deskie eyes appear after 10 minutes without a touch.</p></section>
<section><div class="section-head"><h2>Weather location</h2><p>Set a city for local conditions and forecast.</p></div><label class="field">City or place<input id="location" type="text" maxlength="64" placeholder="e.g. Chennai"><span class="help">Leave blank to estimate from your internet connection.</span></label><p class="help">Weather data credit: <a href="https://open-meteo.com/" target="_blank" rel="noopener noreferrer">Open-Meteo</a> · <a href="https://creativecommons.org/licenses/by/4.0/" target="_blank" rel="noopener noreferrer">CC BY 4.0</a></p></section>
<section><div class="section-head"><h2>Saved Wi-Fi</h2><p>Deskie tries your saved networks when it starts.</p></div><div id="nets" class="empty">Loading networks…</div><button class="danger danger-wide" onclick="clearAll()">Clear all saved networks</button></section>
<div class="actions"><button class="primary" onclick="save()">Save preferences</button><span id="msg" class="status" role="status" aria-live="polite"></span></div><div class="foot">Made for your desk · Deskie by JJ</div></div>
<script>const $=id=>document.getElementById(id);let networks=[];async function load(){try{const s=await(await fetch('/api/settings')).json();$('focus').value=s.focusMinutes;$('break').value=s.breakMinutes;$('location').value=s.location||'';$('auto').checked=s.autoConnect;$('scroll').checked=s.autoScroll;$('showWeather').checked=s.showWeather;$('showForecast').checked=s.showForecast;$('showFocus').checked=s.showFocus;const n=await(await fetch('/api/saved')).json();networks=n.networks||[];renderNetworks()}catch(e){$('msg').textContent='Could not load preferences. Refresh to try again.'}}function renderNetworks(){const root=$('nets');root.replaceChildren();if(!networks.length){root.textContent='No saved networks yet.';root.className='empty';return}root.className='';networks.forEach((v,i)=>{const row=document.createElement('div');row.className='net';const name=document.createElement('strong');name.textContent=v.ssid;const b=document.createElement('button');b.className='danger';b.textContent='Remove';b.onclick=()=>removeNet(i);row.append(name,b);root.append(row)})}async function save(){const b=new URLSearchParams({autoConnect:$('auto').checked?'1':'0',focusMinutes:$('focus').value,breakMinutes:$('break').value,location:$('location').value,autoScroll:$('scroll').checked?'1':'0',showWeather:$('showWeather').checked?'1':'0',showForecast:$('showForecast').checked?'1':'0',showFocus:$('showFocus').checked?'1':'0'});try{const r=await fetch('/api/settings',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b});const d=await r.json();$('msg').textContent=d.ok?'Saved. Your screen choices are ready.':(d.error||'Could not save. Check the values and try again.')}catch(e){$('msg').textContent='Could not reach Deskie. Stay on its Wi-Fi and try again.'}}async function removeNet(i){const b=new URLSearchParams({ssid:networks[i].ssid});const r=await fetch('/api/forget-one',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b});if(r.ok){networks.splice(i,1);renderNetworks();$('msg').textContent='Network removed.'}else $('msg').textContent='Could not remove that network.'}async function clearAll(){if(!confirm('Clear every saved Wi-Fi network? Deskie will restart.'))return;const r=await fetch('/api/forget',{method:'POST'});if(r.ok){networks=[];renderNetworks();$('msg').textContent='Networks cleared. Deskie is restarting.'}else $('msg').textContent='Could not clear networks.'}load()</script></body></html>)PAGE";
  server.send_P(200, "text/html", page);
}

void startSetupAccessPoint() {
  setupPassword = makeSetupPassword();
  WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
    if (event == ARDUINO_EVENT_WIFI_AP_START) {
      Serial.println("[wifi-event] ap_started");
    } else if (event == ARDUINO_EVENT_WIFI_AP_STACONNECTED) {
      const uint8_t *mac = info.wifi_ap_staconnected.mac;
      Serial.printf("[wifi-event] client_associated mac=%02X:%02X:%02X:%02X:%02X:%02X aid=%u\n",
                    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                    info.wifi_ap_staconnected.aid);
    } else if (event == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED) {
      const uint8_t *mac = info.wifi_ap_stadisconnected.mac;
      Serial.printf("[wifi-event] client_disconnected mac=%02X:%02X:%02X:%02X:%02X:%02X aid=%u\n",
                    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                    info.wifi_ap_stadisconnected.aid);
    } else if (event == ARDUINO_EVENT_WIFI_AP_PROBEREQRECVED) {
      const uint8_t *mac = info.wifi_ap_probereqrecved.mac;
      const uint32_t now = millis();
      bool sameMac = hasLoggedProbeMac;
      for (uint8_t i = 0; i < 6 && sameMac; ++i) {
        sameMac = lastProbeMac[i] == mac[i];
      }
      if (!sameMac || now - lastProbeLoggedAt >= 1500) {
        memcpy(lastProbeMac, mac, sizeof(lastProbeMac));
        lastProbeLoggedAt = now;
        hasLoggedProbeMac = true;
        Serial.printf("[wifi-event] probe rssi=%d mac=%02X:%02X:%02X:%02X:%02X:%02X\n",
                      info.wifi_ap_probereqrecved.rssi,
                      mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
      }
    }
  });
  const wifi_mode_t startupMode = (savedNetworkCount > 0 && autoConnect)
                                      ? WIFI_AP_STA
                                      : WIFI_AP;
  const bool modeReady = WiFi.mode(startupMode);
  Serial.printf("[portal] wifi_mode=%s result=%s saved_networks=%u\n",
                startupMode == WIFI_AP ? "AP_ONLY" : "AP_STA",
                modeReady ? "ok" : "failed", savedNetworkCount);
  const bool txPowerReady = WiFi.setTxPower(WIFI_POWER_8_5dBm);
  Serial.printf("[portal] ap_tx_power=%s requested_dbm=8.5 before_ap_config=true\n",
                txPowerReady ? "set" : "failed");
  const esp_err_t eventMaskResult = esp_wifi_set_event_mask(WIFI_EVENT_MASK_NONE);
  Serial.printf("[portal] probe_event_logging=%s error_code=%d\n",
                eventMaskResult == ESP_OK ? "enabled" : "failed",
                static_cast<int>(eventMaskResult));
  const IPAddress apIp(192, 168, 4, 1);
  const IPAddress subnet(255, 255, 255, 0);
  const bool ipReady = WiFi.softAPConfig(apIp, apIp, subnet);
  Serial.printf("[portal] ap_ip_config=%s address=%s subnet=%s\n",
                ipReady ? "ok" : "failed", apIp.toString().c_str(),
                subnet.toString().c_str());

  for (uint8_t attempt = 1; attempt <= 3 && !setupApActive; ++attempt) {
    const char *passphrase = setupPassword.isEmpty() ? nullptr : setupPassword.c_str();
    setupApActive = WiFi.softAP(kSetupSsid, passphrase, 1, false, 4);
    Serial.printf("[portal] ap_start_attempt=%u result=%s mode=%d\n",
                  attempt, setupApActive ? "ok" : "failed",
                  static_cast<int>(WiFi.getMode()));
    if (!setupApActive) {
      WiFi.mode(startupMode);
      delay(250);
    }
  }
  if (setupApActive) {
    wifi_config_t actualConfig = {};
    const esp_err_t configResult = esp_wifi_get_config(WIFI_IF_AP, &actualConfig);
    if (configResult != ESP_OK) {
      Serial.printf("[portal] driver_ap_config_read_failed error_code=%d\n",
                    static_cast<int>(configResult));
    }
    const IPAddress apIp = WiFi.softAPIP();
    dnsServer.start(kDnsPort, "*", apIp);
    Serial.printf("[portal] ap_started ssid=\"%s\" ip=%s security=%s\n",
                  kSetupSsid, apIp.toString().c_str(),
                  "WPA2");
    Serial.printf("[portal] qr_payload_type=wifi_connect setup_url=http://%s/\n",
                  apIp.toString().c_str());
  } else {
    Serial.println("[portal] ap_start_failed; check Wi-Fi radio state");
  }
}

void logAccessPointState() {
  wifi_config_t actualConfig = {};
  const esp_err_t configResult = esp_wifi_get_config(WIFI_IF_AP, &actualConfig);
  uint32_t eventMask = UINT32_MAX;
  const esp_err_t maskResult = esp_wifi_get_event_mask(&eventMask);
  if (configResult == ESP_OK) {
    Serial.printf("[portal] driver_state ap=%s ssid=\"%.*s\" hidden=%u channel=%u auth=%u max_clients=%u tx_power=%d ip=%s clients=%u config_error=%d mask=%lu mask_error=%d\n",
                  setupApActive ? "active" : "inactive",
                  actualConfig.ap.ssid_len,
                  reinterpret_cast<const char *>(actualConfig.ap.ssid),
                  actualConfig.ap.ssid_hidden, actualConfig.ap.channel,
                  static_cast<unsigned>(actualConfig.ap.authmode),
                  actualConfig.ap.max_connection,
                  static_cast<int>(WiFi.getTxPower()),
                  setupApActive ? WiFi.softAPIP().toString().c_str() : "-",
                  static_cast<unsigned>(WiFi.softAPgetStationNum()),
                  static_cast<int>(configResult),
                  static_cast<unsigned long>(eventMask), static_cast<int>(maskResult));
  } else {
    Serial.printf("[portal] driver_state_read_failed error_code=%d\n",
                  static_cast<int>(configResult));
  }
}

}  // namespace

void wifiPortalBegin() {
  preferences.begin(kPreferencesNamespace, false);
  loadPreferences();

  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);

  if (autoConnect && savedNetworkCount > 0) {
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
  if (!setupApActive) startSetupAccessPoint();
  if (setupApActive && !serverStarted) startHttpServer();
  Serial.printf("[settings-portal] requested ap=%s http=%s station=%s page=preferences_only\n",
                setupApActive ? "up" : "down", serverStarted ? "up" : "down",
                WiFi.status() == WL_CONNECTED ? "connected" : "disconnected");
}

void wifiPortalLoop() {
  if (setupApActive) {
    dnsServer.processNextRequest();
  }
  if (serverStarted) {
    server.handleClient();
  }
  if (restartPending && static_cast<int32_t>(millis() - restartAt) >= 0) {
    Serial.println("[system] restarting_after_saved_wifi_clear");
    delay(50);
    ESP.restart();
  }
  handleConnectionAttempt();
  if (WiFi.status() == WL_CONNECTED) lookupIpLocation();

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
                  connectionAttemptActive ? "yes" : "no", savedNetworkCount);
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

bool wifiPortalSettingsActive() { return settingsPortalMode && setupApActive && serverStarted; }
bool wifiPortalAutoScroll() { return autoScroll; }
uint16_t wifiPortalEyeIdleSeconds() { return eyeIdleSeconds; }
uint8_t wifiPortalFocusMinutes() { return focusMinutes; }
bool wifiPortalWeatherScreenEnabled() { return showWeatherScreen; }
bool wifiPortalForecastScreenEnabled() { return showForecastScreen; }
bool wifiPortalFocusScreenEnabled() { return showFocusScreen; }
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
