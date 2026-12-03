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

}  // namespace wifi_portal_internal
