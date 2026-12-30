#pragma once

#include <Arduino.h>
#include <helpers/IdentityStore.h>
#include <helpers/NetworkStateProvider.h>

#if defined(ESP_PLATFORM)
  #include <WiFi.h>
#endif

#include "NetworkPrefs.h"
#include "YlgrWifi.h"

class NetworkService : public NetworkStateProvider {
public:
  NetworkService();

  void begin(FILESYSTEM* fs,
             uint8_t legacy_wifi_powersave = 0,
             const char* legacy_wifi_ssid = nullptr,
             const char* legacy_wifi_pwd = nullptr);
  void end();
  void loop(bool network_required);
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  bool prefsReady() const { return _fs != nullptr; }
#endif

  bool setWifiSSID(const char* ssid);
  bool setWifiPassword(const char* pwd);
  const char* getWifiSSID() const { return _prefs.wifi_ssid; }
  bool setWifiPowerSave(const char* mode);
  const char* getWifiPowerSave() const;
  bool setWifiTxPowerOverride(const char* arg, char* reply, size_t reply_size);
  void formatWifiStatusReply(char* reply, size_t reply_size) const;
  void formatWifiScanReply(char* reply, size_t reply_size);
  void reconnectWifi();

  bool isWifiConnected() const override;
  bool hasTimeSync() const override;

private:
#if defined(ESP_PLATFORM)
  static wifi_ps_type_t toEspPowerSave(uint8_t mode);
  static const char* getPowerSaveLabel(uint8_t mode);
  void applyRfProfile();
  void stopSntpSafe();
  void ensureWifi(bool network_required);
  void updateTimeSync();
#endif
  bool saveWifiCredentials(const NetworkPrefs& next);

  FILESYSTEM* _fs;
  NetworkPrefs _prefs;
  bool _wifi_started;
  bool _sntp_started;
  bool _have_time_sync;
  bool _events_registered;
  YlgrWifi::Retry _retry;
  int8_t        _manual_tx_qdBm; // 0 = auto multi-profile, >0 = quarter-dBm override (34..78)
  time_t        _last_time_sync;
};
