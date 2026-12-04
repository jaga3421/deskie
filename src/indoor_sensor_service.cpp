#include "indoor_sensor_service.h"

#include <Adafruit_BME280.h>
#include <Arduino.h>
#include <Wire.h>
#include <math.h>

namespace {
constexpr uint32_t kSampleIntervalMs = 5UL * 60UL * 1000UL;
constexpr uint8_t kBme280Addresses[] = {0x76, 0x77};

Adafruit_BME280 sensor;
bool sensorFound = false;
bool hasReading = false;
float temperatureC = 0.0f;
float humidityPercent = 0.0f;
uint32_t lastSampleAt = 0;

bool findSensor() {
  for (const uint8_t address : kBme280Addresses) {
    if (sensor.begin(address, &Wire)) {
      sensor.setSampling(Adafruit_BME280::MODE_FORCED,
                         Adafruit_BME280::SAMPLING_X1,   // temperature
                         Adafruit_BME280::SAMPLING_NONE, // pressure is not displayed
                         Adafruit_BME280::SAMPLING_X1,   // humidity
                         Adafruit_BME280::FILTER_OFF);
      sensorFound = true;
      Serial.printf("[indoor] bme280_found address=0x%02X sample_interval_ms=%lu\n",
                    address, static_cast<unsigned long>(kSampleIntervalMs));
      return true;
    }
  }
  sensorFound = false;
  Serial.println("[indoor] bme280_not_found addresses=0x76,0x77 retry_interval_ms=300000");
  return false;
}

void sampleSensor() {
  if (!sensor.takeForcedMeasurement()) {
    Serial.println("[indoor] sample_failed reason=forced_measurement_timeout");
    return;
  }
  const float nextTemperatureC = sensor.readTemperature();
  const float nextHumidityPercent = sensor.readHumidity();
  if (!isfinite(nextTemperatureC) || !isfinite(nextHumidityPercent) ||
      nextHumidityPercent < 0.0f || nextHumidityPercent > 100.0f) {
    Serial.printf("[indoor] sample_failed reason=invalid_values temp_c=%.2f humidity_pct=%.2f\n",
                  nextTemperatureC, nextHumidityPercent);
    return;
  }
  temperatureC = nextTemperatureC;
  humidityPercent = nextHumidityPercent;
  hasReading = true;
  Serial.printf("[indoor] sample_ok temp_c=%.1f humidity_pct=%.1f next_sample_ms=%lu\n",
                temperatureC, humidityPercent, static_cast<unsigned long>(kSampleIntervalMs));
}
}  // namespace

void indoorSensorBegin() {
  lastSampleAt = millis();
  Serial.println("[indoor] service_start bus=i2c shared_with_oled=true");
  if (findSensor()) sampleSensor();
}

void indoorSensorLoop() {
  const uint32_t now = millis();
  if (static_cast<uint32_t>(now - lastSampleAt) < kSampleIntervalMs) return;
  lastSampleAt = now;
  if (!sensorFound && !findSensor()) return;
  sampleSensor();
}

bool indoorSensorReady() { return hasReading; }
float indoorSensorTemperatureC() { return temperatureC; }
float indoorSensorHumidityPercent() { return humidityPercent; }
