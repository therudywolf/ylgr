#include "WebService.h"
#if defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS
  #include "DeviceTls.h"
#endif

#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
  #include <WiFi.h>
#endif

WebService::WebService() : _fs(nullptr), _prefs{}, _runner(nullptr), _network(nullptr), _suspended_for_ota(false) {
#if !defined(YLGR_HUB_STORAGE) || !YLGR_HUB_STORAGE
  WebPrefsStore::setDefaults(_prefs);
#endif
}

void WebService::begin(FILESYSTEM* fs) {
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  _fs = WebPrefsStore::load(fs, _prefs) ? fs : nullptr;
  if (!prefsReady()) end();
#else
  _fs = fs;
  WebPrefsStore::load(_fs, _prefs);
#endif
}

void WebService::end() {
#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
  _panel.stop();
#endif
}

void WebService::suspendForOTA() {
#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
  _suspended_for_ota = true;
  _panel.stop();
#endif
}

void WebService::prepareForOTAStart() {
#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
  _suspended_for_ota = true;
  _panel.stopRedirectServer();
  _panel.notifyOtaStarted();
#endif
}

void WebService::loop() {
#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  if (!prefsReady()) return;
#endif
  ensureWebServer();
  if (_panel.isRunning() && _panel.shouldAutoLock(millis())) {
    _panel.lockSession();
  }
#endif
}

void WebService::setCommandRunner(WebPanelCommandRunner* runner) {
  _runner = runner;
  _panel.setCommandRunner(runner);
}

bool WebService::savePrefs(const WebPrefs& next) {
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  if (!prefsReady() || !WebPrefsStore::save(_fs, next)) return false;
  _prefs = next;
  return true;
#else
  _prefs = next;
  return WebPrefsStore::save(_fs, _prefs);
#endif
}

bool WebService::setWebEnabled(bool enabled) {
  WebPrefs next = _prefs;
  next.web_enabled = enabled ? 1 : 0;
  const bool ok = savePrefs(next);
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  if (!ok) return false;
#endif
  if (!enabled) {
    _suspended_for_ota = false;
  }
  return ok;
}

bool WebService::setWebStatsEnabled(bool enabled) {
  WebPrefs next = _prefs;
  next.web_stats_enabled = enabled ? 1 : 0;
  return savePrefs(next);
}

#if defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS
namespace {
const char* tlsStatus() {
  switch (ylgr_tls::state()) {
    case ylgr_tls::State::Pending: return "pending";
    case ylgr_tls::State::Ready: return "ready";
    case ylgr_tls::State::StorageError: return "storage-error";
    case ylgr_tls::State::Invalid: return "invalid";
    default: return "generation-error";
  }
}
}

void WebService::formatFingerprintReply(char* reply, size_t reply_size) const {
  const auto* id = ylgr_tls::active();
  char hash[65];
  if (id && ylgr_tls::fingerprint(*id, hash, sizeof(hash))) {
    snprintf(reply, reply_size, "> SHA256 %s", hash);
  } else {
    snprintf(reply, reply_size, "> tls:%s", id ? "fingerprint-error" : tlsStatus());
  }
}
#endif

void WebService::formatWebStatusReply(char* reply, size_t reply_size) const {
#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  if (!prefsReady()) {
    snprintf(reply, reply_size, "Err - web settings unreadable");
    return;
  }
#endif
  if (_runner == nullptr || _prefs.web_enabled == 0) {
    snprintf(reply, reply_size, "> web:off");
    return;
  }

#if defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS
  if (!_runner->getWebAdminPassword()) {
    snprintf(reply, reply_size, "> web:setup password via USB");
    return;
  }
  if (!ylgr_tls::active()) {
    snprintf(reply, reply_size, "> web:down tls:%s", tlsStatus());
    return;
  }
#endif

  if (_suspended_for_ota) {
    snprintf(reply, reply_size, "> web:suspended ota");
    return;
  }

  if (!_panel.isRunning() || _network == nullptr || !_network->isWifiConnected()) {
    snprintf(reply, reply_size, "> web:down");
    return;
  }

  snprintf(reply, reply_size, "> web:up url:https://%s/ auth:%s", WiFi.localIP().toString().c_str(),
           _panel.hasSessionToken() ? "unlocked" : "locked");
#else
  snprintf(reply, reply_size, "> web:unsupported");
#endif
}

#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
void WebService::ensureWebServer() {
  bool enabled = _runner != nullptr && _prefs.web_enabled != 0 && _network != nullptr && _network->isWifiConnected();
#if defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS
  enabled = enabled && _runner->getWebAdminPassword() && ylgr_tls::active();
#endif
  _startup.update(_panel, enabled, _suspended_for_ota, millis());
}
#endif
