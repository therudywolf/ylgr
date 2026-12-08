#include "NetworkService.h"

#include <helpers/TxtDataHelpers.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(ESP_PLATFORM)
  #include <WiFi.h>
  #include <esp_wifi.h>
  #include <esp_sntp.h>
  #include <lwip/inet.h>
#endif

namespace {

#if defined(ESP_PLATFORM)
constexpr unsigned long kWifiAttemptWindowMillis = 18000;   // 18s full window for all-channel scan + WPA + DHCP
constexpr unsigned long kWifiFastRetrySettleMs   = 3000;    // Quick retry after explicit DISCONNECTED event
// When the router stays unreachable (weak internal 2.4 GHz antenna: the bench test saw the AP at -83 dBm and AUTH_EXPIRE) the
// cool-down grows 25s -> 60s -> 120s -> 300s (capped at the last step). Reset on connect or manual reconnect.
constexpr unsigned long kWifiBackoffSteps[4] = { 25000UL, 60000UL, 120000UL, 300000UL };
constexpr uint8_t       kWifiNumProfiles         = 4;
constexpr uint8_t       kWifiMaxFastAttempts     = 4;       // Test all 4 RF profiles before silent cooldown
constexpr time_t kMinSaneEpoch = 1767225600;                // 2026-01-01T00:00:00Z
constexpr time_t kMaxOutOfSync = 86400;                     // 24h

struct WifiRfProfile {
  const char* label;
  uint8_t protocol_mask;
  int8_t max_tx_qdBm; // units of 0.25 dBm (e.g. 78 = 19.5 dBm)
};

// RF profiles verified live on a Heltec V4.3 with a WPA2/WPA3 home router:
// All profiles keep 802.11b/g/n HT20 + PMF enabled because WPA2/WPA3 routers require HT capabilities.
// 0: 19.5 dBm 11b/g/n HT20 - live-proven 1.2s 1st-try connect on Heltec V4.3 internal SMD 2.4 GHz antenna!
// 1: 18.5 dBm 11b/g/n HT20 - high-power linear fallback (also live-proven 1st-try connect)
// 2: 17.5 dBm 11b/g/n HT20 - balanced wall-penetration fallback
// 3: 16.0 dBm 11b/g/n HT20 - close-range anti-saturation fallback
const WifiRfProfile kRfProfiles[kWifiNumProfiles] = {
  {"19.5dBm_bgn", WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N, 78},
  {"18.5dBm_bgn", WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N, 74},
  {"17.5dBm_bgn", WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N, 70},
  {"16.0dBm_bgn", WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N, 64},
};

volatile uint8_t       g_last_disc_reason = 0;
volatile unsigned long g_last_disc_ms = 0;
volatile uint32_t      g_disc_count = 0;
volatile uint32_t      g_conn_count = 0;
volatile uint8_t       g_assoc_channel = 0;
volatile bool          g_got_disconnect_since_attempt = false;

const char* wifiReasonName(uint8_t r) {
  switch (r) {
    case 0:   return "NONE";
    case 1:   return "UNSPECIFIED";
    case 2:   return "AUTH_EXPIRE";
    case 3:   return "AUTH_LEAVE";
    case 4:   return "ASSOC_EXPIRE";
    case 5:   return "ASSOC_TOOMANY";
    case 6:   return "NOT_AUTHED";
    case 7:   return "NOT_ASSOCED";
    case 8:   return "ASSOC_LEAVE";
    case 14:  return "MIC_FAILURE";
    case 15:  return "4WAY_TIMEOUT";
    case 23:  return "802_1X_FAIL";
    case 200: return "BEACON_TIMEOUT";
    case 201: return "NO_AP_FOUND";
    case 202: return "AUTH_FAIL";
    case 203: return "ASSOC_FAIL";
    case 204: return "HANDSHAKE_TIMEOUT";
    case 205: return "CONNECTION_FAIL";
    case 206: return "AP_TSF_RESET";
    default:  return "OTHER";
  }
}

const char* wifiAuthName(wifi_auth_mode_t m) {
  switch (m) {
    case WIFI_AUTH_OPEN:            return "OPEN";
    case WIFI_AUTH_WEP:             return "WEP";
    case WIFI_AUTH_WPA_PSK:         return "WPA";
    case WIFI_AUTH_WPA2_PSK:        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA/2";
    case WIFI_AUTH_WPA3_PSK:        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA2/3";
    default:                        return "ENT/OTH";
  }
}

void onWifiArduinoEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_CONNECTED: {
      const auto& c = info.wifi_sta_connected;
      g_assoc_channel = c.channel;
      Serial.printf("[WIFI] ASSOCIATED ch=%u bssid=%02X:%02X:%02X:%02X:%02X:%02X auth=%u\n",
                    c.channel, c.bssid[0], c.bssid[1], c.bssid[2], c.bssid[3], c.bssid[4], c.bssid[5],
                    (unsigned)c.authmode);
      break;
    }
    case ARDUINO_EVENT_WIFI_STA_GOT_IP: {
      g_conn_count++;
      g_got_disconnect_since_attempt = false;
      Serial.printf("[WIFI] GOT_IP ip=%s gw=%s rssi=%d ch=%u\n",
                    WiFi.localIP().toString().c_str(),
                    WiFi.gatewayIP().toString().c_str(),
                    WiFi.RSSI(),
                    (unsigned)WiFi.channel());
      break;
    }
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED: {
      const uint8_t reason = info.wifi_sta_disconnected.reason;
      g_last_disc_reason = reason;
      g_last_disc_ms = millis();
      g_disc_count++;
      g_got_disconnect_since_attempt = true;
      Serial.printf("[WIFI] DISCONNECTED reason=%u(%s) total_disc=%lu\n",
                    (unsigned)reason, wifiReasonName(reason), (unsigned long)g_disc_count);
      break;
    }
    default:
      break;
  }
}

int getWifiQualityPercent(int rssi_dbm) {
  if (rssi_dbm <= -100) {
    return 0;
  }
  if (rssi_dbm >= -50) {
    return 100;
  }
  return 2 * (rssi_dbm + 100);
}

const char* getWifiQualityLabel(int rssi_dbm) {
  if (rssi_dbm >= -60) {
    return "excellent";
  }
  if (rssi_dbm >= -67) {
    return "good";
  }
  if (rssi_dbm >= -75) {
    return "fair";
  }
  return "poor";
}
#endif

}  // namespace

NetworkService::NetworkService()
    : _fs(nullptr), _prefs{}, _wifi_started(false), _sntp_started(false), _have_time_sync(false),
      _events_registered(false), _last_wifi_attempt(0), _wifi_backoff_until(0), _last_keepalive_ms(0),
      _wifi_fail_count(0), _preferred_profile(0), _active_profile(0), _manual_tx_qdBm(0), _last_time_sync(0),
      _backoff_level(0) {
  NetworkPrefsStore::setDefaults(_prefs);
}

void NetworkService::begin(FILESYSTEM* fs,
                           uint8_t legacy_wifi_powersave,
                           const char* legacy_wifi_ssid,
                           const char* legacy_wifi_pwd) {
  _fs = fs;
  NetworkPrefsStore::load(_fs, _prefs, legacy_wifi_powersave, legacy_wifi_ssid, legacy_wifi_pwd);
#if defined(ESP_PLATFORM)
  // Stationary repeater runs on mains power: force power-save OFF if previously set to modem-sleep (causes DTIM drops!)
  if (_prefs.wifi_powersave != 0) {
    _prefs.wifi_powersave = 0;
    savePrefs();
  }
  if (!_events_registered) {
    WiFi.onEvent(onWifiArduinoEvent);
    _events_registered = true;
  }
#endif
}

#if defined(ESP_PLATFORM)
void NetworkService::stopSntpSafe() {
  if (sntp_enabled()) {
    sntp_stop();
  }
  _sntp_started = false;
  _have_time_sync = false;
}
#endif

void NetworkService::end() {
#if defined(ESP_PLATFORM)
  stopSntpSafe();
  if (_wifi_started) {
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
  }
#endif
  _wifi_started = false;
  _last_wifi_attempt = 0;
  _wifi_backoff_until = 0;
  _wifi_fail_count = 0;
}

void NetworkService::loop(bool network_required) {
#if defined(ESP_PLATFORM)
  ensureWifi(network_required);
  updateTimeSync();
#else
  (void)network_required;
#endif
}

bool NetworkService::savePrefs() {
  return NetworkPrefsStore::save(_fs, _prefs);
}

bool NetworkService::setWifiSSID(const char* ssid) {
  if (ssid == nullptr) {
    return false;
  }
  StrHelper::strncpy(_prefs.wifi_ssid, ssid, sizeof(_prefs.wifi_ssid));
  bool ok = savePrefs();
  reconnectWifi();
  return ok;
}

bool NetworkService::setWifiPassword(const char* pwd) {
  if (pwd == nullptr) {
    return false;
  }
  StrHelper::strncpy(_prefs.wifi_pwd, pwd, sizeof(_prefs.wifi_pwd));
  bool ok = savePrefs();
  reconnectWifi();
  return ok;
}

bool NetworkService::setWifiPowerSave(const char* mode) {
  if (mode == nullptr) {
    return false;
  }

  // Power save is fixed to none on this mains-powered hub (begin() forces it back to 0 on every boot),
  // so only 'none' is accepted; anything else would silently revert after a reboot.
  if (strcmp(mode, "none") != 0) {
    return false;
  }
  if (_prefs.wifi_powersave == 0) {
    return true;
  }
  _prefs.wifi_powersave = 0;
  bool ok = savePrefs();
#if defined(ESP_PLATFORM)
  if (_wifi_started) {
    esp_wifi_set_ps(toEspPowerSave(_prefs.wifi_powersave));
  }
#endif
  return ok;
}

const char* NetworkService::getWifiPowerSave() const {
#if defined(ESP_PLATFORM)
  return getPowerSaveLabel(_prefs.wifi_powersave);
#else
  return "unsupported";
#endif
}

bool NetworkService::setWifiTxPowerOverride(const char* arg, char* reply, size_t reply_size) {
#if defined(ESP_PLATFORM)
  if (!arg || !arg[0]) return false;
  while (*arg == ' ') arg++;
  if (strncmp(arg, "auto", 4) == 0) {
    _manual_tx_qdBm = 0;
    reconnectWifi();
    snprintf(reply, reply_size, "OK - wifi.txpower auto");
    return true;
  }
  float dbm = strtof(arg, nullptr);
  if (dbm < 8.5f || dbm > 19.5f) {
    snprintf(reply, reply_size, "Err - use auto or 8.5..19.5");
    return false;
  }
  _manual_tx_qdBm = static_cast<int8_t>(dbm * 4.0f + 0.5f);
  if (_wifi_started) {
    esp_wifi_set_max_tx_power(_manual_tx_qdBm);
  }
  snprintf(reply, reply_size, "OK - wifi.txpower %.2fdBm", _manual_tx_qdBm * 0.25f);
  return true;
#else
  (void)arg;
  snprintf(reply, reply_size, "Err - unsupported");
  return false;
#endif
}

void NetworkService::formatWifiStatusReply(char* reply, size_t reply_size) const {
#if defined(ESP_PLATFORM)
  const char* status = "disconnected";
  const char* state = "disconnected";
  wl_status_t wifi_status = _wifi_started ? WiFi.status() : WL_DISCONNECTED;
  if (_prefs.wifi_ssid[0] == 0) {
    status = "unconfigured";
    state = "unconfigured";
  } else if (_wifi_started && wifi_status == WL_CONNECTED) {
    status = "connected";
    state = "connected";
  } else if (_wifi_started) {
    status = "connecting";
  } else if (_wifi_backoff_until != 0) {
    status = "backoff";
  }

  switch (wifi_status) {
    case WL_IDLE_STATUS:     state = "idle"; break;
    case WL_NO_SSID_AVAIL:   state = "no_ssid"; break;
    case WL_SCAN_COMPLETED:  state = "scan_completed"; break;
    case WL_CONNECTED:       state = "connected"; break;
    case WL_CONNECT_FAILED:  state = "connect_failed"; break;
    case WL_CONNECTION_LOST: state = "connection_lost"; break;
    case WL_DISCONNECTED:    state = "disconnected"; break;
    default:                 state = "unknown"; break;
  }

  int8_t tx_qdbm = 0;
  if (_wifi_started) {
    esp_wifi_get_max_tx_power(&tx_qdbm);
  }

  if (wifi_status == WL_CONNECTED) {
    const int rssi_dbm = WiFi.RSSI();
    snprintf(reply, reply_size,
             "> ssid:%s status:%s ip:%s ch:%u rssi:%d(%s) tx:%.1fdBm prof:%s up:%lu disc:%lu(%u)",
             _prefs.wifi_ssid, status, WiFi.localIP().toString().c_str(),
             (unsigned)WiFi.channel(), rssi_dbm, getWifiQualityLabel(rssi_dbm),
             tx_qdbm * 0.25f, kRfProfiles[_active_profile % kWifiNumProfiles].label,
             (unsigned long)g_conn_count, (unsigned long)g_disc_count, (unsigned)g_last_disc_reason);
  } else {
    snprintf(reply, reply_size,
             "> ssid:%s status:%s state:%s prof:%s try:%u rsn:%u(%s) disc:%lu bo:%u",
             _prefs.wifi_ssid[0] ? _prefs.wifi_ssid : "-",
             status, state,
             kRfProfiles[_active_profile % kWifiNumProfiles].label,
             (unsigned)_wifi_fail_count,
             (unsigned)g_last_disc_reason, wifiReasonName(g_last_disc_reason),
             (unsigned long)g_disc_count, (unsigned)_backoff_level);
  }
#else
  snprintf(reply, reply_size, "> wifi:unsupported");
#endif
}

void NetworkService::formatWifiScanReply(char* reply, size_t reply_size) {
#if defined(ESP_PLATFORM)
  const bool was_connected = isWifiConnected();
  const bool started_here = !_wifi_started;
  if (!_wifi_started) {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    wifi_country_t ru_country = {};
    memcpy(ru_country.cc, "RU", 2);
    ru_country.schan = 1;
    ru_country.nchan = 13;
    ru_country.policy = WIFI_COUNTRY_POLICY_MANUAL;
    esp_wifi_set_country(&ru_country);
  } else if (!was_connected) {
    esp_wifi_disconnect();
    delay(50);
  }

  Serial.println("[WIFI-SCAN] Scanning ch 1..13 (120ms/ch)...");
  int n = WiFi.scanNetworks(false, true, false, 120);
  if (n < 0) {
    snprintf(reply, reply_size, "> scan failed (%d)", n);
    if (started_here) {
      WiFi.mode(WIFI_OFF);
    } else if (!was_connected) {
      _last_wifi_attempt = 0; // trigger immediate reconnect
    }
    return;
  }

  int target_matches = 0;
  int best_target_rssi = -127;
  int best_target_ch = 0;
  wifi_auth_mode_t best_target_auth = WIFI_AUTH_OPEN;

  for (int i = 0; i < n; ++i) {
    String ssid = WiFi.SSID(i);
    int32_t rssi = WiFi.RSSI(i);
    int32_t ch = WiFi.channel(i);
    wifi_auth_mode_t auth = WiFi.encryptionType(i);
    const uint8_t* bssid = WiFi.BSSID(i);
    bool is_target = (_prefs.wifi_ssid[0] != 0 && ssid == _prefs.wifi_ssid);
    if (i < 15 || is_target) {
      Serial.printf("[WIFI-SCAN] #%02d ch=%2d rssi=%4d auth=%-6s bssid=%02X:%02X:%02X:%02X:%02X:%02X ssid='%s'%s\n",
                    i, (int)ch, (int)rssi, wifiAuthName(auth),
                    bssid ? bssid[0] : 0, bssid ? bssid[1] : 0, bssid ? bssid[2] : 0,
                    bssid ? bssid[3] : 0, bssid ? bssid[4] : 0, bssid ? bssid[5] : 0,
                    ssid.c_str(), is_target ? " <-- TARGET" : "");
    }
    if (is_target) {
      target_matches++;
      if (rssi > best_target_rssi) {
        best_target_rssi = rssi;
        best_target_ch = ch;
        best_target_auth = auth;
      }
    }
  }

  if (target_matches > 0) {
    snprintf(reply, reply_size, "> ap_total:%d '%s':found(%d) best_ch:%d rssi:%d auth:%s",
             n, _prefs.wifi_ssid, target_matches, best_target_ch, best_target_rssi, wifiAuthName(best_target_auth));
  } else {
    String top1 = (n > 0) ? WiFi.SSID(0) : String("-");
    int top1_rssi = (n > 0) ? WiFi.RSSI(0) : 0;
    int top1_ch = (n > 0) ? WiFi.channel(0) : 0;
    snprintf(reply, reply_size, "> ap_total:%d '%s':NOT_FOUND! top:'%s'(ch%d,%ddBm)",
             n, _prefs.wifi_ssid[0] ? _prefs.wifi_ssid : "-", top1.c_str(), top1_ch, top1_rssi);
  }

  WiFi.scanDelete();
  if (started_here) {
    // The scan brought STA up only for itself (_wifi_started is still false): switch it off again.
    // ensureWifi() re-inits Wi-Fi when needed; _wifi_backoff_until / _last_wifi_attempt stay untouched
    // so an active cool-down is not cancelled.
    WiFi.mode(WIFI_OFF);
  } else if (!was_connected) {
    _last_wifi_attempt = 0; // STA was already on and not connected: retry right away
  }
#else
  snprintf(reply, reply_size, "> wifi:unsupported");
#endif
}

void NetworkService::reconnectWifi() {
  _backoff_level = 0;   // manual / watchdog reconnect starts again from the shortest cool-down
#if defined(ESP_PLATFORM)
  stopSntpSafe();
  if (_wifi_started) {
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
  }
#endif
  _wifi_started = false;
  _last_wifi_attempt = 0;
  _wifi_backoff_until = 0;
  _wifi_fail_count = 0;
}

bool NetworkService::isWifiConnected() const {
#if defined(ESP_PLATFORM)
  return _wifi_started && WiFi.status() == WL_CONNECTED;
#else
  return false;
#endif
}

bool NetworkService::hasTimeSync() const {
#if defined(ESP_PLATFORM)
  if (_have_time_sync) return true;
  time_t now = time(nullptr);
  return now >= kMinSaneEpoch && now < (_last_time_sync + kMaxOutOfSync);
#else
  return false;
#endif
}

#if defined(ESP_PLATFORM)
wifi_ps_type_t NetworkService::toEspPowerSave(uint8_t mode) {
  switch (mode) {
    case 1:
      return WIFI_PS_MIN_MODEM;
    case 2:
      return WIFI_PS_MAX_MODEM;
    default:
      return WIFI_PS_NONE;
  }
}

const char* NetworkService::getPowerSaveLabel(uint8_t mode) {
  switch (mode) {
    case 1:
      return "min";
    case 2:
      return "max";
    default:
      return "none";
  }
}

void NetworkService::applyRfProfile(uint8_t profile_idx) {
  _active_profile = profile_idx % kWifiNumProfiles;
  const WifiRfProfile& p = kRfProfiles[_active_profile];
  esp_wifi_set_protocol(WIFI_IF_STA, p.protocol_mask);
  if (p.protocol_mask & WIFI_PROTOCOL_11N) {
    esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
  }
  const int8_t target_qdbm = (_manual_tx_qdBm > 0) ? _manual_tx_qdBm : p.max_tx_qdBm;
  esp_wifi_set_max_tx_power(target_qdbm);
  esp_wifi_set_inactive_time(WIFI_IF_STA, 30); // Tolerate up to 30s of missed beacons in noisy 2.4 GHz
  esp_wifi_set_ps(toEspPowerSave(_prefs.wifi_powersave));
  // Arduino re-applies its own _sleepEnabled (default MIN_MODEM) on every STA_START; keep it at 'none' (powersave is fixed to none)
  WiFi.setSleep(false);
}

void NetworkService::ensureWifi(bool network_required) {
  if (!network_required) {
    if (_wifi_started) {
      stopSntpSafe();
      WiFi.disconnect(true, false);
      WiFi.mode(WIFI_OFF);
      _wifi_started = false;
    }
    _wifi_backoff_until = 0;
    _wifi_fail_count = 0;
    return;
  }

  if (_prefs.wifi_ssid[0] == 0) {
    reconnectWifi();
    return;
  }

  const unsigned long now_ms = millis();

  if (_wifi_started && WiFi.status() == WL_CONNECTED) {
    if (_wifi_fail_count != 0 || _preferred_profile != _active_profile) {
      _preferred_profile = _active_profile; // Lock onto the RF profile that succeeded!
    }
    _wifi_fail_count = 0;
    _wifi_backoff_until = 0;
    _backoff_level = 0;
    _last_wifi_attempt = 0; // after a later drop the first reconnect must use the proven profile, not count a failure
    // Enforce zero modem sleep & detect silent ghost-disassociations every 30s
    if (_last_keepalive_ms == 0 || (now_ms - _last_keepalive_ms) >= 30000UL) {
      _last_keepalive_ms = now_ms ? now_ms : 1;
      esp_wifi_set_ps(toEspPowerSave(_prefs.wifi_powersave));
      if (WiFi.RSSI() == 0) {
        Serial.println("[WIFI] Ghost association detected (RSSI=0), reconnecting...");
        reconnectWifi();
      }
    }
    return;
  }

  if (_wifi_backoff_until != 0) {
    if ((long)(now_ms - _wifi_backoff_until) < 0) {
      return;  // Keep Wi-Fi radio completely OFF so 2.4 GHz scans don't desensitize LoRa LNA
    }
    _wifi_backoff_until = 0;
    _wifi_fail_count = 0;
  }

  if (_wifi_started) {
    const unsigned long elapsed = now_ms - _last_wifi_attempt;
    // Wait full window unless ESP-IDF explicitly emitted DISCONNECTED and settle time passed
    const bool early_fail = g_got_disconnect_since_attempt && (elapsed >= kWifiFastRetrySettleMs);
    if (_last_wifi_attempt != 0 && !early_fail && elapsed < kWifiAttemptWindowMillis) {
      return;
    }

    if (_last_wifi_attempt != 0) {
      _wifi_fail_count++;
    }
    if (_last_wifi_attempt != 0 && _wifi_fail_count >= kWifiMaxFastAttempts) {
      const unsigned long cool = kWifiBackoffSteps[_backoff_level < 3 ? _backoff_level : 3];
      Serial.printf("[WIFI] %u profile attempts exhausted, cooling down %lus (level %u)\n",
                    (unsigned)_wifi_fail_count, cool / 1000UL, (unsigned)_backoff_level);
      if (_backoff_level < 3) _backoff_level++;
      stopSntpSafe();
      WiFi.disconnect(true, false);
      WiFi.mode(WIFI_OFF);
      _wifi_started = false;
      _wifi_backoff_until = (now_ms + cool) ? (now_ms + cool) : 1;
      return;
    }
    esp_wifi_disconnect();
  }

  if (!_wifi_started) {
    stopSntpSafe();
    sntp_servermode_dhcp(1);
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false); // Prevent Arduino ISR reconnect from racing our multi-profile state machine
    WiFi.mode(WIFI_STA);

    wifi_country_t ru_country = {};
    memcpy(ru_country.cc, "RU", 2);
    ru_country.schan = 1;
    ru_country.nchan = 13;
    ru_country.policy = WIFI_COUNTRY_POLICY_MANUAL;
    esp_wifi_set_country(&ru_country);

    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    WiFi.setMinSecurity(_prefs.wifi_pwd[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN);   // refuse WPA1/TKIP, accept WPA2, WPA2/WPA3, WPA3

    // Initialize Arduino STA netif/DHCP without connecting yet so we can apply PMF & RF profile cleanly
    WiFi.begin(_prefs.wifi_ssid, _prefs.wifi_pwd, 0, nullptr, false);

    _wifi_started = true;
  }

  // Ensure WPA/WPA2/WPA3-Mixed compatibility (PMF capable=true, required=false, full sensitivity threshold)
  wifi_config_t conf = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK) {
    conf.sta.pmf_cfg.capable = true;
    conf.sta.pmf_cfg.required = false;
    conf.sta.listen_interval = 3;
    conf.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    conf.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    conf.sta.threshold.rssi = -127;
    conf.sta.threshold.authmode = _prefs.wifi_pwd[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    esp_wifi_set_config(WIFI_IF_STA, &conf);
  }

  const uint8_t next_profile = (_preferred_profile + _wifi_fail_count) % kWifiNumProfiles;
  applyRfProfile(next_profile);

  int8_t actual_qdbm = 0;
  esp_wifi_get_max_tx_power(&actual_qdbm);
  Serial.printf("[WIFI] Connect attempt #%u ssid='%s' profile=%s tx=%.2fdBm\n",
                (unsigned)(_wifi_fail_count + 1), _prefs.wifi_ssid,
                kRfProfiles[_active_profile].label, actual_qdbm * 0.25f);

  g_got_disconnect_since_attempt = false;
  _last_wifi_attempt = now_ms ? now_ms : 1;
  esp_wifi_connect();
}

void NetworkService::updateTimeSync() {
  bool prev_have_time_sync = _have_time_sync;
  if (!_wifi_started || WiFi.status() != WL_CONNECTED) {
    _have_time_sync = false;
    return;
  }

  if (!_sntp_started) {
    if (sntp_enabled()) {
      sntp_stop();
    }
    setenv("TZ", "UTC0", 1);
    tzset();

    const ip_addr_t* dhcp_srv = sntp_getserver(0);
    bool have_dhcp_ntp = dhcp_srv && !ip_addr_isany(dhcp_srv);

    if (have_dhcp_ntp) {
      sntp_setservername(1, "0.ru.pool.ntp.org");
      sntp_setservername(2, "ntp.ix.ru");
    } else {
      sntp_setservername(0, "0.ru.pool.ntp.org");
      sntp_setservername(1, "ntp.ix.ru");
      sntp_setservername(2, "ntp21.vniiftri.ru");
    }

    sntp_init();
    _sntp_started = true;
  }

  sntp_sync_status_t sync_status = sntp_get_sync_status();
  time_t now = time(nullptr);
  bool sane_time = now >= kMinSaneEpoch;
  bool sync_ready = sync_status == SNTP_SYNC_STATUS_COMPLETED || sync_status == SNTP_SYNC_STATUS_IN_PROGRESS;
  _have_time_sync = sane_time && (sync_ready || prev_have_time_sync);

  if (_have_time_sync) _last_time_sync = now;
}
#endif
