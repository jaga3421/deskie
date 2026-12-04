#pragma once

#include <Arduino.h>

void wifiPortalBegin();
void wifiPortalLoop();
void wifiPortalStartSettings();
void wifiPortalStopSettings();
bool wifiPortalSettingsActive();
uint32_t wifiPortalScreenDurationMs();
uint32_t wifiPortalSettingsQrDurationMs();
bool wifiPortalEyesEnabled();
bool wifiPortalIndoorScreenEnabled();
bool wifiPortalWeatherScreenEnabled();
bool wifiPortalForecastScreenEnabled();
String wifiPortalGreetingName();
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
