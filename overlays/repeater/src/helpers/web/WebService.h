#pragma once

#include <Arduino.h>
#include <helpers/IdentityStore.h>
#include <helpers/NetworkStateProvider.h>

#include "WebPanelServer.h"
#include "WebPanelStartup.h"
#include "WebPrefs.h"

class WebService {
public:
  WebService();

  void begin(FILESYSTEM* fs);
  void end();
  void loop();
  void suspendForOTA();
  void prepareForOTAStart();

  void setCommandRunner(WebPanelCommandRunner* runner);
  void setNetworkStateProvider(NetworkStateProvider* network) { _network = network; }

  bool setWebEnabled(bool enabled);
  bool setWebStatsEnabled(bool enabled);
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  bool prefsReady() const { return _fs != nullptr; }
  bool isWebEnabled() const { return prefsReady() && (_prefs.web_enabled != 0 || _panel.isRunning()); }
  bool isWebStatsEnabled() const { return prefsReady() && _prefs.web_stats_enabled != 0; }
#else
  bool isWebEnabled() const { return _prefs.web_enabled != 0 || _panel.isRunning(); }
  bool isWebStatsEnabled() const { return _prefs.web_stats_enabled != 0; }
#endif

  void formatWebStatusReply(char* reply, size_t reply_size) const;
#if defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS
  void formatFingerprintReply(char* reply, size_t reply_size) const;
#endif
  bool isPanelRunning() const { return _panel.isRunning(); }
  bool isPanelUnlocked() const { return _panel.hasSessionToken(); }

private:
#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
  void ensureWebServer();
  WebPanelStartup _startup;
#endif
  bool savePrefs(const WebPrefs& next);

  FILESYSTEM* _fs;
  WebPrefs _prefs;
  WebPanelCommandRunner* _runner;
  NetworkStateProvider* _network;
  WebPanelServer _panel;
  bool _suspended_for_ota;
};
