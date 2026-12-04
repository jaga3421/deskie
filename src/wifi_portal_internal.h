#pragma once

#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>

#include "wifi_network_store.h"

// Private implementation contract shared by the Wi-Fi portal components.
namespace wifi_portal_internal {
extern WebServer server;
extern DNSServer dnsServer;
extern Preferences preferences;
extern SavedNetwork attemptQueue[kMaxSavedNetworks];
extern uint8_t attemptQueueCount;
extern bool autoConnect;
extern uint8_t screenDurationSeconds;
extern uint8_t settingsQrDurationSeconds;
extern bool setupApActive;
extern bool serverStarted;
extern bool connectionAttemptActive;
extern bool restartPending;
extern uint32_t restartAt;
extern bool portalShutdownPending;
extern uint32_t portalShutdownAt;
extern uint8_t currentAttemptIndex;
extern uint32_t attemptStartedAt;
extern String setupPassword;
extern String lastConnectionError;
extern uint32_t lastPortalHeartbeatAt;
extern uint32_t lastProbeLoggedAt;
extern uint8_t lastProbeMac[6];
extern bool hasLoggedProbeMac;
extern bool timeSyncStarted;
extern bool settingsPortalMode;
extern String explicitLocation;
extern String greetingName;
extern bool showEyes;
extern bool showIndoorScreen;
extern bool showWeatherScreen;
extern bool showForecastScreen;
extern String ipDerivedLocation;
extern float ipLatitude;
extern float ipLongitude;
extern bool hasIpCoordinates;
extern uint32_t lastIpLocationLookupAt;
extern bool stationWasConnected;
extern const char kSetupSsid[];

void startSetupAccessPoint();
void startHttpServer();
void sendSettingsPage();
void stopSetupPortal();
void startTimeSync();
bool getLocalDateTime(String &timeText, String &dateText);
void beginConnectionSequence();
void handleConnectionAttempt();
void logAccessPointState();
void lookupIpLocation();
String jsonEscape(const String &value);
}  // namespace wifi_portal_internal
