#pragma once

#include <Arduino.h>
#include <Preferences.h>

constexpr uint8_t kMaxSavedNetworks = 3;

struct SavedNetwork {
  String ssid;
  String password;
};

// The store owns saved-network records and their NVS keys. The portal supplies
// its already-open Preferences handle so all settings share one namespace.
void wifiNetworkStoreBegin(Preferences &preferences);
uint8_t wifiNetworkCount();
SavedNetwork wifiNetworkAt(uint8_t index);
void wifiNetworkSaveAtFront(const String &ssid, const String &password);
bool wifiNetworkRemoveAt(uint8_t index);
uint8_t wifiNetworkClear();
