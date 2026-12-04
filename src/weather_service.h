#pragma once

#include <Arduino.h>

struct WeatherForecastHour {
  String localTime;
  int temperatureC = 0;
  int precipitationPercent = 0;
  int weatherCode = 0;
};

void weatherServiceBegin();
void weatherServiceLoop();
bool weatherServiceReady();
bool weatherServiceIsDay();
String weatherServiceLocation();
String weatherServiceDescription();
int weatherServiceTemperatureC();
int weatherServiceHumidityPercent();
uint32_t weatherServiceAgeMinutes();
uint8_t weatherServiceForecastCount();
WeatherForecastHour weatherServiceForecastAt(uint8_t index);
String weatherCodeDescription(int code);
