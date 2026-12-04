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
constexpr uint8_t kDnsPort = 53;

void stopSetupPortal() {
  const bool keepSettingsServer = settingsPortalMode && WiFi.status() == WL_CONNECTED;
  if (serverStarted && !keepSettingsServer) {
    server.stop();
    serverStarted = false;
    Serial.println("[http] server_stopped station_connected=true");
  } else if (keepSettingsServer) {
    Serial.println("[http] server_kept mode=station_settings");
  }
  dnsServer.stop();
  const bool apStopped = WiFi.softAPdisconnect(true);
  setupApActive = false;
  portalShutdownPending = false;
  const bool modeReady = WiFi.mode(WIFI_STA);
  Serial.printf("[portal] stopped result=%s wifi_mode_sta=%s reason=station_connected http_kept=%s\n",
                apStopped ? "ok" : "failed", modeReady ? "ok" : "failed",
                keepSettingsServer ? "true" : "false");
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
  const wifi_mode_t startupMode = (wifiNetworkCount() > 0 && autoConnect)
                                      ? WIFI_AP_STA
                                      : WIFI_AP;
  const bool modeReady = WiFi.mode(startupMode);
  Serial.printf("[portal] wifi_mode=%s result=%s saved_networks=%u\n",
                startupMode == WIFI_AP ? "AP_ONLY" : "AP_STA",
                modeReady ? "ok" : "failed", wifiNetworkCount());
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


}  // namespace wifi_portal_internal
