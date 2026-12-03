#include "wifi_network_store.h"

namespace {
Preferences *storePreferences = nullptr;
SavedNetwork networks[kMaxSavedNetworks];
uint8_t networkCount = 0;

void persist() {
  if (!storePreferences) return;
  storePreferences->putUChar("count", networkCount);
  for (uint8_t i = 0; i < kMaxSavedNetworks; ++i) {
    const String ssidKey = String("ssid") + i;
    const String passwordKey = String("pass") + i;
    if (i < networkCount) {
      storePreferences->putString(ssidKey.c_str(), networks[i].ssid);
      storePreferences->putString(passwordKey.c_str(), networks[i].password);
    } else {
      if (storePreferences->isKey(ssidKey.c_str())) storePreferences->remove(ssidKey.c_str());
      if (storePreferences->isKey(passwordKey.c_str())) storePreferences->remove(passwordKey.c_str());
    }
  }
}
}  // namespace

void wifiNetworkStoreBegin(Preferences &preferences) {
  storePreferences = &preferences;
  networkCount = 0;
  const uint8_t storedCount = preferences.getUChar("count", 0);
  if (storedCount > kMaxSavedNetworks) {
    Serial.printf("[store] invalid_network_count=%u; clamping_to=%u\n",
                  storedCount, kMaxSavedNetworks);
  }
  const uint8_t slotsToRead = min<uint8_t>(storedCount, kMaxSavedNetworks);
  for (uint8_t i = 0; i < slotsToRead; ++i) {
    const String ssidKey = String("ssid") + i;
    const String passwordKey = String("pass") + i;
    String ssid = preferences.getString(ssidKey.c_str(), "");
    String password = preferences.getString(passwordKey.c_str(), "");
    if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 64) {
      Serial.printf("[store] skipped_invalid_network slot=%u ssid_length=%u password_length=%u\n",
                    i, static_cast<unsigned>(ssid.length()), static_cast<unsigned>(password.length()));
      continue;
    }
    bool duplicate = false;
    for (uint8_t j = 0; j < networkCount; ++j) duplicate |= networks[j].ssid == ssid;
    if (duplicate) {
      Serial.printf("[store] skipped_duplicate_ssid slot=%u\n", i);
      continue;
    }
    networks[networkCount].ssid = ssid;
    networks[networkCount].password = password;
    ++networkCount;
  }
  if (networkCount != storedCount) persist();
  Serial.printf("[store] loaded_networks=%u\n", networkCount);
  for (uint8_t i = 0; i < networkCount; ++i) {
    Serial.printf("[store] network_order=%u ssid=\"%s\"\n", i + 1, networks[i].ssid.c_str());
  }
}

uint8_t wifiNetworkCount() { return networkCount; }

SavedNetwork wifiNetworkAt(uint8_t index) {
  return index < networkCount ? networks[index] : SavedNetwork();
}

void wifiNetworkSaveAtFront(const String &ssid, const String &password) {
  bool alreadySaved = false;
  for (uint8_t i = 0; i < networkCount; ++i) alreadySaved |= networks[i].ssid == ssid;
  const String evictedSsid = (!alreadySaved && networkCount == kMaxSavedNetworks)
                                 ? networks[kMaxSavedNetworks - 1].ssid : String();
  SavedNetwork reordered[kMaxSavedNetworks];
  reordered[0].ssid = ssid;
  reordered[0].password = password;
  uint8_t nextIndex = 1;
  for (uint8_t i = 0; i < networkCount && nextIndex < kMaxSavedNetworks; ++i) {
    if (networks[i].ssid == ssid) continue;
    reordered[nextIndex++] = networks[i];
  }
  for (uint8_t i = 0; i < kMaxSavedNetworks; ++i) networks[i] = reordered[i];
  if (!alreadySaved && networkCount < kMaxSavedNetworks) ++networkCount;
  persist();
  if (!evictedSsid.isEmpty()) {
    Serial.printf("[store] evicted_least_recent_network ssid=\"%s\"\n", evictedSsid.c_str());
  }
  Serial.printf("[store] network_saved ssid=\"%s\" count=%u priority=1\n",
                ssid.c_str(), networkCount);
}

bool wifiNetworkRemoveAt(uint8_t index) {
  if (index >= networkCount) return false;
  const String removedSsid = networks[index].ssid;
  for (uint8_t i = index; i + 1 < networkCount; ++i) networks[i] = networks[i + 1];
  --networkCount;
  networks[networkCount] = SavedNetwork();
  persist();
  Serial.printf("[store] saved_network_removed ssid=\"%s\" remaining=%u\n",
                removedSsid.c_str(), networkCount);
  return true;
}

uint8_t wifiNetworkClear() {
  const uint8_t removedCount = networkCount;
  networkCount = 0;
  for (uint8_t i = 0; i < kMaxSavedNetworks; ++i) networks[i] = SavedNetwork();
  persist();
  return removedCount;
}
