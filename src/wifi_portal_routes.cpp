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
#include "firmware_version.h"

namespace wifi_portal_internal {
namespace {
String urlEncodeQuery(const String &value) {
  static const char hex[] = "0123456789ABCDEF";
  String encoded;
  encoded.reserve(value.length() * 3);
  for (size_t i = 0; i < value.length(); ++i) {
    const uint8_t c = static_cast<uint8_t>(value[i]);
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      encoded += static_cast<char>(c);
    } else {
      encoded += '%';
      encoded += hex[c >> 4];
      encoded += hex[c & 0x0f];
    }
  }
  return encoded;
}
}  // namespace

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
  wifiNetworkSaveAtFront(ssid, password);
  beginConnectionSequence();
  server.send(200, "application/json",
              "{\"ok\":true,\"message\":\"Saved on Deskie. Trying this network first, then your other saved networks.\"}");
}



void handleForgetNetworks() {
  const uint8_t removedCount = wifiNetworkClear();
  for (uint8_t i = 0; i < kMaxSavedNetworks; ++i) {
    attemptQueue[i] = SavedNetwork();
  }
  attemptQueueCount = 0;
  connectionAttemptActive = false;
  Serial.printf("[store] saved_networks_cleared removed=%u remaining=%u auto_connect_preference=%s\n",
                removedCount, wifiNetworkCount(), autoConnect ? "preserved" : "disabled");
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Connection", "close");
  server.send(200, "application/json", "{\"ok\":true,\"message\":\"Saved Wi-Fi cleared; restarting in setup mode.\"}");
  restartPending = true;
  restartAt = millis() + 700;
  Serial.println("[system] saved_wifi_clear_restart_scheduled delay_ms=700");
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
  response += ",\"savedCount\":" + String(wifiNetworkCount());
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
  String response = "{\"count\":" + String(wifiNetworkCount()) + ",\"networks\":[";
  for (uint8_t i = 0; i < wifiNetworkCount(); ++i) {
    if (i > 0) response += ',';
    response += "{\"ssid\":\"" + jsonEscape(wifiNetworkAt(i).ssid) + "\"}";
  }
  response += "]}";
  server.send(200, "application/json", response);
}



void handleGetSettings() {
  String response = "{\"autoConnect\":";
  response += autoConnect ? "true" : "false";
  response += ",\"screenDurationSeconds\":" + String(screenDurationSeconds);
  response += ",\"qrDurationSeconds\":" + String(settingsQrDurationSeconds);
  response += ",\"location\":\"" + jsonEscape(explicitLocation) + "\"";
  response += ",\"greetingName\":\"" + jsonEscape(greetingName) + "\"";
  response += ",\"showEyes\":" + String(showEyes ? "true" : "false");
  response += ",\"showIndoor\":" + String(showIndoorScreen ? "true" : "false");
  response += ",\"showWeather\":" + String(showWeatherScreen ? "true" : "false");
  response += ",\"showForecast\":" + String(showForecastScreen ? "true" : "false");
  response += ",\"version\":\"" DESKIE_FIRMWARE_VERSION "\"}";
  server.send(200, "application/json", response);
}



void handleSaveSettings() {
  bool nextAutoConnect = autoConnect;
  String nextLocation = explicitLocation;
  String nextGreetingName = greetingName;
  uint8_t nextScreenDuration = screenDurationSeconds;
  uint8_t nextQrDuration = settingsQrDurationSeconds;
  bool nextShowEyes = showEyes;
  bool nextShowIndoor = showIndoorScreen;
  bool nextShowWeather = showWeatherScreen;
  bool nextShowForecast = showForecastScreen;
  auto parseBool = [](const char *key, bool &target) -> bool {
    if (!server.hasArg(key)) return true;
    const String value = server.arg(key);
    if (value != "0" && value != "1") return false;
    target = value == "1";
    return true;
  };
  auto parseRange = [](const char *key, int minimum, int maximum, int &target) -> bool {
    if (!server.hasArg(key)) return true;
    const String text = server.arg(key);
    if (text.isEmpty()) return false;
    char *end = nullptr;
    const long value = strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' || value < minimum || value > maximum) return false;
    target = static_cast<int>(value);
    return true;
  };
  int parsedScreenDuration = nextScreenDuration;
  int parsedQrDuration = nextQrDuration;
  if (!parseBool("autoConnect", nextAutoConnect) || !parseBool("showEyes", nextShowEyes) ||
      !parseBool("showIndoor", nextShowIndoor) || !parseBool("showWeather", nextShowWeather) ||
      !parseBool("showForecast", nextShowForecast) ||
      !parseRange("screenDurationSeconds", 5, 120, parsedScreenDuration) ||
      !parseRange("qrDurationSeconds", 3, 30, parsedQrDuration)) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Invalid setting value.\"}");
    return;
  }
  nextScreenDuration = static_cast<uint8_t>(parsedScreenDuration);
  nextQrDuration = static_cast<uint8_t>(parsedQrDuration);
  if (server.hasArg("location")) {
    nextLocation = server.arg("location").substring(0, 64);
    nextLocation.trim();
  }
  if (server.hasArg("greetingName")) {
    nextGreetingName = server.arg("greetingName");
    nextGreetingName.trim();
    String cleanName;
    cleanName.reserve(16);
    for (size_t i = 0; i < nextGreetingName.length() && cleanName.length() < 16; ++i) {
      const uint8_t c = static_cast<uint8_t>(nextGreetingName[i]);
      if (c >= 0x20 && c != 0x7f) cleanName += static_cast<char>(c);
    }
    nextGreetingName = cleanName;
    if (nextGreetingName.isEmpty()) nextGreetingName = "Friend";
  }
  autoConnect = nextAutoConnect;
  screenDurationSeconds = nextScreenDuration;
  settingsQrDurationSeconds = nextQrDuration;
  explicitLocation = nextLocation;
  greetingName = nextGreetingName;
  showEyes = nextShowEyes;
  showIndoorScreen = nextShowIndoor;
  showWeatherScreen = nextShowWeather;
  showForecastScreen = nextShowForecast;

  preferences.putBool("auto", autoConnect);
  preferences.putString("location", explicitLocation);
  preferences.putString("greetName", greetingName);
  preferences.putUChar("screenSec", screenDurationSeconds);
  preferences.putUChar("qrSec", settingsQrDurationSeconds);
  preferences.putBool("showEyes", showEyes);
  preferences.putBool("screenIndoor", showIndoorScreen);
  preferences.putBool("screenWeather", showWeatherScreen);
  preferences.putBool("screenForecast", showForecastScreen);
  preferences.remove("focus");
  preferences.remove("break");
  preferences.remove("scroll");
  preferences.remove("screenFocus");
  Serial.printf("[settings] saved auto_connect=%s screen_duration_s=%u qr_duration_s=%u eyes=%s indoor=%s weather=%s forecast=%s location=%s greeting_name=\"%s\"\n",
                autoConnect ? "true" : "false", screenDurationSeconds,
                settingsQrDurationSeconds, showEyes ? "on" : "off",
                showIndoorScreen ? "on" : "off", showWeatherScreen ? "on" : "off",
                showForecastScreen ? "on" : "off",
                explicitLocation.isEmpty() ? "ip_fallback" : explicitLocation.c_str(),
                greetingName.c_str());
  server.send(200, "application/json", "{\"ok\":true}");
}


void handleLocationSearch() {
  String query = server.arg("q");
  query.trim();
  if (query.length() < 3) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Type at least 3 letters.\"}");
    return;
  }
  if (WiFi.status() != WL_CONNECTED) {
    server.send(503, "application/json", "{\"ok\":false,\"error\":\"Connect Deskie to Wi-Fi to search places.\"}");
    return;
  }
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(4500);
  const String url = "http://geocoding-api.open-meteo.com/v1/search?name=" +
                     urlEncodeQuery(query) + "&count=8&language=en&format=json";
  Serial.printf("[location] suggestions_started query_length=%u provider=Open-Meteo\n",
                static_cast<unsigned>(query.length()));
  if (!http.begin(client, url)) {
    server.send(502, "application/json", "{\"ok\":false,\"error\":\"Could not reach place search.\"}");
    return;
  }
  const int status = http.GET();
  if (status != HTTP_CODE_OK) {
    http.end();
    Serial.printf("[location] suggestions_failed http_status=%d\n", status);
    server.send(502, "application/json", "{\"ok\":false,\"error\":\"Place search is temporarily unavailable.\"}");
    return;
  }
  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, http.getStream());
  http.end();
  if (error) {
    server.send(502, "application/json", "{\"ok\":false,\"error\":\"Could not read place search results.\"}");
    return;
  }
  JsonArray results = doc["results"].as<JsonArray>();
  String response = "{\"ok\":true,\"locations\":[";
  bool first = true;
  for (JsonObject result : results) {
    String label = result["name"] | "";
    const String admin = result["admin1"] | "";
    const String country = result["country"] | "";
    if (!admin.isEmpty() && admin != label) label += ", " + admin;
    if (!country.isEmpty()) label += ", " + country;
    if (!first) response += ',';
    first = false;
    response += "{\"label\":\"" + jsonEscape(label) + "\"}";
  }
  response += "]}";
  Serial.printf("[location] suggestions_ready count=%u\n",
                static_cast<unsigned>(results.size()));
  server.send(200, "application/json", response);
}


void startHttpServer() {
  static bool routesRegistered = false;
  if (serverStarted) {
    Serial.println("[http] server_already_started=true");
    return;
  }
  if (!routesRegistered) {
    server.on("/", HTTP_GET, []() { settingsPortalMode ? sendSettingsPage() : sendPortalPage(); });
    server.on("/index.html", HTTP_GET, []() { settingsPortalMode ? sendSettingsPage() : sendPortalPage(); });
    server.on("/api/scan", HTTP_GET, handleScan);
    server.on("/api/connect", HTTP_POST, handleConnect);
    server.on("/api/forget", HTTP_POST, handleForgetNetworks);
    server.on("/api/forget-one", HTTP_POST, []() {
      const String target = server.arg("ssid");
      int found = -1;
      for (uint8_t i = 0; i < wifiNetworkCount(); ++i) if (wifiNetworkAt(i).ssid == target) found = i;
      if (found < 0) { server.send(404, "application/json", "{\"ok\":false}"); return; }
      if (!wifiNetworkRemoveAt(static_cast<uint8_t>(found))) {
        server.send(404, "application/json", "{\"ok\":false}");
        return;
      }
      server.send(200, "application/json", "{\"ok\":true}");
    });
    server.on("/api/status", HTTP_GET, handleStatus);
    server.on("/api/saved", HTTP_GET, handleSavedNetworks);
    server.on("/api/settings", HTTP_GET, handleGetSettings);
    server.on("/api/settings", HTTP_POST, handleSaveSettings);
    server.on("/api/location-search", HTTP_GET, handleLocationSearch);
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
    routesRegistered = true;
  }
  server.begin();
  serverStarted = true;
  Serial.printf("[http] server_started port=80 mode=%s address=%s\n",
                WiFi.status() == WL_CONNECTED ? "station" : "setup_ap",
                WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str()
                                             : WiFi.softAPIP().toString().c_str());
}



void sendSettingsPage() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html", kSettingsPage);
}

}  // namespace wifi_portal_internal
