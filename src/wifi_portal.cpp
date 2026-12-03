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

namespace {

constexpr uint8_t kMaxSavedNetworks = 3;
constexpr uint32_t kConnectionTimeoutMs = 10000;
constexpr uint32_t kPortalShutdownGraceMs = 8000;
constexpr uint32_t kPortalHeartbeatMs = 5000;
constexpr uint32_t kIpLocationRetryMs = 60000;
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
bool showWeatherScreen = true;
bool showForecastScreen = true;
bool showFocusScreen = true;
String ipDerivedLocation;
float ipLatitude = 0.0f;
float ipLongitude = 0.0f;
bool hasIpCoordinates = false;
uint32_t lastIpLocationLookupAt = 0;
bool stationWasConnected = false;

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
  const uint8_t storedCount = preferences.getUChar("count", 0);
  if (storedCount > kMaxSavedNetworks) {
    Serial.printf("[store] invalid_network_count=%u; clamping_to=%u\n",
                  storedCount, kMaxSavedNetworks);
  }
  savedNetworkCount = 0;
  for (uint8_t i = 0; i < min<uint8_t>(storedCount, kMaxSavedNetworks); ++i) {
    const String ssidKey = String("ssid") + i;
    const String passwordKey = String("pass") + i;
    String ssid = preferences.getString(ssidKey.c_str(), "");
    String password = preferences.getString(passwordKey.c_str(), "");
    if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 64) {
      Serial.printf("[store] skipped_invalid_network slot=%u ssid_length=%u password_length=%u\n",
                    i, static_cast<unsigned>(ssid.length()), static_cast<unsigned>(password.length()));
      continue;
    }
    bool duplicate = false;
    for (uint8_t j = 0; j < savedNetworkCount; ++j) duplicate |= savedNetworks[j].ssid == ssid;
    if (duplicate) {
      Serial.printf("[store] skipped_duplicate_ssid slot=%u\n", i);
      continue;
    }
    savedNetworks[savedNetworkCount].ssid = ssid;
    savedNetworks[savedNetworkCount].password = password;
    ++savedNetworkCount;
  }
  if (savedNetworkCount != storedCount) persistNetworkList();

  autoConnect = preferences.getBool("auto", true);
  focusMinutes = preferences.getUChar("focus", 25);
  breakMinutes = preferences.getUChar("break", 5);
  explicitLocation = preferences.getString("location", "");
  autoScroll = preferences.getBool("scroll", false);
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
  response += ",\"showWeather\":" + String(showWeatherScreen ? "true" : "false");
  response += ",\"showForecast\":" + String(showForecastScreen ? "true" : "false");
  response += ",\"showFocus\":" + String(showFocusScreen ? "true" : "false") + "}";
  server.send(200, "application/json", response);
}

void handleSaveSettings() {
  bool nextAutoConnect = autoConnect;
  uint8_t nextFocusMinutes = focusMinutes;
  uint8_t nextBreakMinutes = breakMinutes;
  String nextLocation = explicitLocation;
  bool nextAutoScroll = autoScroll;
  bool nextShowWeather = showWeatherScreen;
  bool nextShowForecast = showForecastScreen;
  bool nextShowFocus = showFocusScreen;
  auto parseBool = [](const char *key, bool &target) -> bool {
    if (!server.hasArg(key)) return true;
    const String value = server.arg(key);
    if (value != "0" && value != "1") return false;
    target = value == "1";
    return true;
  };
  auto parseMinutes = [](const char *key, int &target) -> bool {
    if (!server.hasArg(key)) return true;
    const String text = server.arg(key);
    if (text.isEmpty()) return false;
    char *end = nullptr;
    const long value = strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' || value < 1 || value > 120) return false;
    target = static_cast<int>(value);
    return true;
  };
  int parsedFocusMinutes = nextFocusMinutes;
  int parsedBreakMinutes = nextBreakMinutes;
  if (!parseBool("autoConnect", nextAutoConnect) || !parseBool("autoScroll", nextAutoScroll) ||
      !parseBool("showWeather", nextShowWeather) || !parseBool("showForecast", nextShowForecast) ||
      !parseBool("showFocus", nextShowFocus) ||
      !parseMinutes("focusMinutes", parsedFocusMinutes) ||
      !parseMinutes("breakMinutes", parsedBreakMinutes)) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Invalid setting value.\"}");
    return;
  }
  if (parsedBreakMinutes > 60) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Break duration must be 1 to 60 minutes.\"}");
    return;
  }
  nextFocusMinutes = static_cast<uint8_t>(parsedFocusMinutes);
  nextBreakMinutes = static_cast<uint8_t>(parsedBreakMinutes);
  if (server.hasArg("location")) {
    nextLocation = server.arg("location").substring(0, 64);
    nextLocation.trim();
  }
  autoConnect = nextAutoConnect;
  focusMinutes = nextFocusMinutes;
  breakMinutes = nextBreakMinutes;
  explicitLocation = nextLocation;
  autoScroll = nextAutoScroll;
  showWeatherScreen = nextShowWeather;
  showForecastScreen = nextShowForecast;
  showFocusScreen = nextShowFocus;

  preferences.putBool("auto", autoConnect);
  preferences.putUChar("focus", focusMinutes);
  preferences.putUChar("break", breakMinutes);
  preferences.putString("location", explicitLocation);
  preferences.putBool("scroll", autoScroll);
  preferences.putBool("screenWeather", showWeatherScreen);
  preferences.putBool("screenForecast", showForecastScreen);
  preferences.putBool("screenFocus", showFocusScreen);
  Serial.printf("[settings] saved screens=weather:%s,forecast:%s,focus:%s auto_connect=%s focus_min=%u break_min=%u location=%s auto_scroll=%s\n",
                showWeatherScreen ? "on" : "off", showForecastScreen ? "on" : "off",
                showFocusScreen ? "on" : "off",
                autoConnect ? "true" : "false", focusMinutes, breakMinutes,
                explicitLocation.isEmpty() ? "ip_fallback" : explicitLocation.c_str(),
                autoScroll ? "true" : "false");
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
  server.send_P(200, "text/html", kSettingsPage);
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
                  autoConnect ? "true" : "false", savedNetworkCount,
                  connectionAttemptActive ? "yes" : "no");
    if (autoConnect && savedNetworkCount && !connectionAttemptActive) {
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
