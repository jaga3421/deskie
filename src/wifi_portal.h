#pragma once

#include <Arduino.h>

void wifiPortalBegin();
void wifiPortalLoop();
void wifiPortalStartSettings();
bool wifiPortalSettingsActive();
bool wifiPortalAutoScroll();
uint16_t wifiPortalEyeIdleSeconds();
uint8_t wifiPortalFocusMinutes();
bool wifiPortalWeatherScreenEnabled();
bool wifiPortalForecastScreenEnabled();
bool wifiPortalFocusScreenEnabled();
String wifiPortalLocalDate();
String wifiPortalLocalSeconds();
bool wifiPortalTimeReady();
String wifiPortalDisplayLocation();
String wifiPortalManualLocation();
bool wifiPortalIpCoordinates(float &latitude, float &longitude);

bool wifiPortalStationConnected();
bool wifiPortalStationConnecting();
bool wifiPortalSetupApActive();
String wifiPortalSetupSsid();
String wifiPortalSetupPassword();
String wifiPortalQrPayload();
String wifiPortalStationSsid();
String wifiPortalStationIp();
String wifiPortalLocalTime();
