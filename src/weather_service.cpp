#include "weather_service.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <math.h>

#include "wifi_portal.h"

namespace {
constexpr uint32_t kWeatherRefreshMs = 5UL * 60UL * 1000UL;
constexpr uint32_t kGeocodeRetryMs = 60UL * 1000UL;
constexpr uint8_t kForecastSlots = 3;

bool hasCoordinates = false;
bool hasWeather = false;
float latitude = 0;
float longitude = 0;
int currentTemperatureC = 0;
int currentHumidityPercent = 0;
int currentWeatherCode = 0;
bool currentIsDay = false;
String locationName;
String geocodedManualName;
String configuredManualLocation;
uint32_t lastWeatherAttemptAt = 0;
uint32_t lastWeatherSuccessAt = 0;
uint32_t lastGeocodeAttemptAt = 0;
WeatherForecastHour forecast[kForecastSlots];
uint8_t forecastCount = 0;

String urlEncode(const String &value) {
  static const char hex[] = "0123456789ABCDEF";
  String result;
  result.reserve(value.length() * 3);
  for (size_t i = 0; i < value.length(); ++i) {
    const uint8_t c = static_cast<uint8_t>(value[i]);
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' || c == ',') {
      result += static_cast<char>(c);
    } else {
      result += '%';
      result += hex[c >> 4];
      result += hex[c & 0x0F];
    }
  }
  return result;
}

bool geocodeManualLocation(const String &place) {
  if (place.isEmpty()) return false;
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(4500);
  const String url = "http://geocoding-api.open-meteo.com/v1/search?name=" +
                     urlEncode(place) + "&count=1&language=en&format=json";
  Serial.printf("[weather] geocode_started place=\"%s\" provider=Open-Meteo\n", place.c_str());
  if (!http.begin(client, url)) {
    Serial.println("[weather] geocode_failed reason=http_begin");
    return false;
  }
  const int status = http.GET();
  bool success = false;
  if (status == HTTP_CODE_OK) {
    const String payload = http.getString();
    JsonDocument doc;
    const DeserializationError error = deserializeJson(doc, payload);
    JsonArray results = doc["results"].as<JsonArray>();
    if (!error && !results.isNull() && results.size() > 0) {
      JsonObject result = results[0];
      if (result["latitude"].is<float>() && result["longitude"].is<float>()) {
        latitude = result["latitude"].as<float>();
        longitude = result["longitude"].as<float>();
        locationName = result["name"] | place;
        const String admin = result["admin1"] | "";
        const String country = result["country"] | "";
        if (!admin.isEmpty() && admin != locationName) locationName += ", " + admin;
        if (!country.isEmpty()) locationName += ", " + country;
        geocodedManualName = place;
        hasCoordinates = true;
        lastWeatherAttemptAt = 0;
        success = true;
        Serial.printf("[weather] geocode_success place=\"%s\" resolved=\"%s\" lat=%.4f lon=%.4f\n",
                      place.c_str(), locationName.c_str(), latitude, longitude);
      }
    }
    if (!success) Serial.printf("[weather] geocode_failed reason=no_match_or_json error=%s\n", error.c_str());
  } else {
    Serial.printf("[weather] geocode_failed http_status=%d\n", status);
  }
  http.end();
  return success;
}

bool acquireCoordinates() {
  const String manual = wifiPortalManualLocation();
  if (!manual.isEmpty()) {
    if (manual != geocodedManualName || !hasCoordinates) return geocodeManualLocation(manual);
    return true;
  }
  float ipLat = 0, ipLon = 0;
  if (wifiPortalIpCoordinates(ipLat, ipLon)) {
    const bool changed = !hasCoordinates || fabsf(latitude - ipLat) > 0.0001f ||
                         fabsf(longitude - ipLon) > 0.0001f;
    latitude = ipLat;
    longitude = ipLon;
    hasCoordinates = true;
    if (changed) lastWeatherAttemptAt = 0;
    geocodedManualName = "";
    if (changed || locationName.isEmpty()) locationName = wifiPortalDisplayLocation();
    return true;
  }
  return false;
}

bool fetchWeather() {
  char url[440];
  snprintf(url, sizeof(url),
           "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,weather_code,is_day"
           "&hourly=temperature_2m,precipitation_probability,weather_code"
           "&forecast_days=2&timezone=auto",
           latitude, longitude);
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(5000);
  Serial.printf("[weather] fetch_started lat=%.4f lon=%.4f refresh_minutes=5\n", latitude, longitude);
  if (!http.begin(client, url)) {
    Serial.println("[weather] fetch_failed reason=http_begin");
    return false;
  }
  const int status = http.GET();
  bool success = false;
  if (status == HTTP_CODE_OK) {
    const String payload = http.getString();
    JsonDocument doc;
    const DeserializationError error = deserializeJson(doc, payload);
    JsonObject current = doc["current"].as<JsonObject>();
    if (!error && !current.isNull() && current["temperature_2m"].is<float>() &&
        current["relative_humidity_2m"].is<int>()) {
      currentTemperatureC = lroundf(current["temperature_2m"].as<float>());
      currentHumidityPercent = current["relative_humidity_2m"].as<int>();
      currentWeatherCode = current["weather_code"] | 0;
      currentIsDay = (current["is_day"] | 0) != 0;
      forecastCount = 0;
      JsonArray times = doc["hourly"]["time"].as<JsonArray>();
      JsonArray temps = doc["hourly"]["temperature_2m"].as<JsonArray>();
      JsonArray rain = doc["hourly"]["precipitation_probability"].as<JsonArray>();
      JsonArray codes = doc["hourly"]["weather_code"].as<JsonArray>();
      const String currentHour = String(current["time"] | "").substring(0, 13);
      for (size_t i = 0; i < times.size() && i < temps.size() && forecastCount < kForecastSlots; ++i) {
        const String slot = times[i].as<String>();
        if (slot.substring(0, 13) <= currentHour) continue;
        const int hour24 = slot.substring(11, 13).toInt();
        const int hour12 = (hour24 % 12 == 0) ? 12 : hour24 % 12;
        char displayTime[6] = {};
        snprintf(displayTime, sizeof(displayTime), "%d%s", hour12,
                 hour24 >= 12 ? "PM" : "AM");
        forecast[forecastCount].localTime = displayTime;
        forecast[forecastCount].temperatureC = lroundf(temps[i].as<float>());
        forecast[forecastCount].precipitationPercent = i < rain.size() ? (rain[i] | 0) : 0;
        forecast[forecastCount].weatherCode = i < codes.size() ? (codes[i] | 0) : 0;
        ++forecastCount;
      }
      success = true;
      hasWeather = true;
      lastWeatherSuccessAt = millis();
      Serial.printf("[weather] fetch_success location=\"%s\" temp_c=%d humidity_pct=%d condition=%s daylight=%s forecast_hours=%u\n",
                    locationName.c_str(), currentTemperatureC, currentHumidityPercent,
                    weatherCodeDescription(currentWeatherCode).c_str(),
                    currentIsDay ? "day" : "night", forecastCount);
    } else {
      Serial.printf("[weather] fetch_failed reason=json error=%s\n", error.c_str());
    }
  } else {
    Serial.printf("[weather] fetch_failed http_status=%d\n", status);
  }
  http.end();
  return success;
}
}  // namespace

void weatherServiceBegin() {
  Serial.println("[weather] service_ready refresh_interval_ms=300000 source=Open-Meteo units=Celsius");
}

void weatherServiceLoop() {
  if (!wifiPortalStationConnected()) return;
  const uint32_t now = millis();
  const String manual = wifiPortalManualLocation();
  if (manual != configuredManualLocation) {
    configuredManualLocation = manual;
    hasCoordinates = false;
    geocodedManualName = "";
    locationName = "";
    forecastCount = 0;
    hasWeather = false;
    lastWeatherAttemptAt = 0;
    lastWeatherSuccessAt = 0;
    lastGeocodeAttemptAt = 0;
    Serial.printf("[weather] location_changed manual=%s cached_weather_cleared=true\n",
                  manual.isEmpty() ? "ip_fallback" : manual.c_str());
  }
  if (!manual.isEmpty() && !hasCoordinates) {
    if (!lastGeocodeAttemptAt || now - lastGeocodeAttemptAt >= kGeocodeRetryMs) {
      lastGeocodeAttemptAt = now;
      geocodeManualLocation(manual);
    }
  } else if (manual.isEmpty() && !hasCoordinates) {
    acquireCoordinates();
  }
  if (manual.isEmpty() && hasCoordinates && wifiPortalIpCoordinates(latitude, longitude) && locationName.isEmpty())
    locationName = wifiPortalDisplayLocation();
  if (hasCoordinates && (!lastWeatherAttemptAt || now - lastWeatherAttemptAt >= kWeatherRefreshMs)) {
    lastWeatherAttemptAt = now;
    fetchWeather();
  }
}

bool weatherServiceReady() { return hasWeather; }
bool weatherServiceIsDay() { return currentIsDay; }
String weatherServiceLocation() {
  const String manual = wifiPortalManualLocation();
  String location = (!manual.isEmpty() && manual != geocodedManualName)
                        ? manual
                        : (locationName.isEmpty() ? wifiPortalDisplayLocation() : locationName);
  const int comma = location.indexOf(',');
  if (comma >= 0) location = location.substring(0, comma);
  location.trim();
  return location;
}
String weatherServiceDescription() { return weatherCodeDescription(currentWeatherCode); }
int weatherServiceTemperatureC() { return currentTemperatureC; }
int weatherServiceHumidityPercent() { return currentHumidityPercent; }
uint32_t weatherServiceAgeMinutes() { return hasWeather ? (millis() - lastWeatherSuccessAt) / 60000UL : 0; }
uint8_t weatherServiceForecastCount() { return forecastCount; }
WeatherForecastHour weatherServiceForecastAt(uint8_t index) {
  return index < forecastCount ? forecast[index] : WeatherForecastHour();
}

String weatherCodeDescription(int code) {
  switch (code) {
    case 0: return "Clear";
    case 1: return "Mostly clear";
    case 2: return "Partly cloudy";
    case 3: return "Overcast";
    case 45: case 48: return "Foggy";
    case 51: case 53: case 55: return "Drizzle";
    case 56: case 57: return "Freezing drizzle";
    case 61: case 63: case 65: return "Rain";
    case 66: case 67: return "Freezing rain";
    case 71: case 73: case 75: case 77: return "Snow";
    case 80: case 81: case 82: return "Showers";
    case 85: case 86: return "Snow showers";
    case 95: case 96: case 99: return "Thunderstorm";
    default: return "Cloudy";
  }
}
