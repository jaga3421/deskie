#include "indoor_sensor_service.h"

#include <Arduino.h>
#include <DHT.h>
#include <math.h>

namespace {
constexpr uint32_t kSampleIntervalMs = 5UL * 60UL * 1000UL;
constexpr uint32_t kRetryIntervalMs = 10UL * 1000UL;
constexpr uint8_t kDataPad = 7;

DHT sensor(kDataPad, DHT11);
bool hasReading = false;
float temperatureC = 0.0f;
float humidityPercent = 0.0f;
uint32_t lastSampleAt = 0;

bool sampleSensor() {
  const float nextHumidityPercent = sensor.readHumidity();
  const float nextTemperatureC = sensor.readTemperature();
  if (!isfinite(nextTemperatureC) || !isfinite(nextHumidityPercent) ||
      nextTemperatureC < 0.0f || nextTemperatureC > 50.0f ||
      nextHumidityPercent < 0.0f || nextHumidityPercent > 100.0f ||
      (nextTemperatureC == 0.0f && nextHumidityPercent == 0.0f)) {
    const char *reason = isfinite(nextTemperatureC) && isfinite(nextHumidityPercent) &&
                                 nextTemperatureC == 0.0f && nextHumidityPercent == 0.0f
                             ? "all_zero_sensor_payload"
                             : "invalid_or_out_of_range_reading";
    Serial.printf("[indoor] dht11_sample_failed reason=%s temp_c=%.2f humidity_pct=%.2f data_pad=%u retry_ms=%lu check_sensor_3v3_gnd_data_pad7_and_pullup\n",
                  reason,
                  nextTemperatureC, nextHumidityPercent, kDataPad,
                  static_cast<unsigned long>(kRetryIntervalMs));
    return false;
  }
  temperatureC = nextTemperatureC;
  humidityPercent = nextHumidityPercent;
  hasReading = true;
  Serial.printf("[indoor] dht11_sample_ok temp_c=%.1f humidity_pct=%.1f data_pad=%u next_sample_ms=%lu\n",
                temperatureC, humidityPercent, kDataPad,
                static_cast<unsigned long>(kSampleIntervalMs));
  return true;
}
}  // namespace

void indoorSensorBegin() {
  lastSampleAt = millis();
  sensor.begin();
  Serial.printf("[indoor] service_start sensor=DHT11 data_pad=%u sample_interval_ms=%lu retry_interval_ms=%lu\n",
                kDataPad, static_cast<unsigned long>(kSampleIntervalMs),
                static_cast<unsigned long>(kRetryIntervalMs));
  sampleSensor();
}

void indoorSensorLoop() {
  const uint32_t now = millis();
  const uint32_t interval = hasReading ? kSampleIntervalMs : kRetryIntervalMs;
  if (static_cast<uint32_t>(now - lastSampleAt) < interval) return;
  lastSampleAt = now;
  sampleSensor();
}

bool indoorSensorReady() { return hasReading; }
float indoorSensorTemperatureC() { return temperatureC; }
float indoorSensorHumidityPercent() { return humidityPercent; }
