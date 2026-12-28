#pragma once

#include <stddef.h>
#include <string.h>

namespace WebPanelText {

// Only for the login and command bodies consumed as C strings. Read the
// entire body before rejecting embedded NULs, even across receive boundaries.
template <typename Receive>
bool readBody(char* buffer, size_t capacity, size_t length, Receive receive) {
  if (!buffer || length == 0 || length >= capacity) return false;
  size_t offset = 0;
  while (offset < length) {
    const int count = receive(buffer + offset, length - offset);
    if (count <= 0 || static_cast<size_t>(count) > length - offset) return false;
    offset += static_cast<size_t>(count);
  }
  buffer[length] = 0;
  return memchr(buffer, 0, length) == nullptr;
}

}  // namespace WebPanelText

#if defined(ESP_PLATFORM)
  #include <WiFi.h>
  #if !defined(WITH_WEB_PANEL)
    #define WITH_WEB_PANEL 1
  #endif
  #if WITH_WEB_PANEL
    #include <esp_https_server.h>
    #include <esp_http_server.h>
  #endif
#endif

class WebPanelCommandRunner {
public:
  virtual ~WebPanelCommandRunner() = default;
  virtual void runWebCommand(const char* command, char* reply, size_t reply_size) = 0;
  virtual const char* getWebAdminPassword() const = 0;
  virtual bool isWebStatsEnabled() const { return false; }
  virtual bool formatWebStatsSummaryJson(char* reply, size_t reply_size) {
    if (reply != nullptr && reply_size > 0) {
      reply[0] = 0;
    }
    return false;
  }
  virtual bool formatWebStatsSeriesJson(const char* series, char* reply, size_t reply_size) {
    (void)series;
    if (reply != nullptr && reply_size > 0) {
      reply[0] = 0;
    }
    return false;
  }
};

class WebPanelServer {
public:
  WebPanelServer();

  void setCommandRunner(WebPanelCommandRunner* runner);
  bool start();
#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
  bool startRedirectServer();
  bool isRedirectRunning() const { return _redirect_server != nullptr; }
#endif
  void stop();
  void stopRedirectServer();
  bool isRunning() const;
  bool hasSessionToken() const;
  bool shouldAutoLock(unsigned long now_ms) const;
  void lockSession();
  void notifyOtaStarted();

private:
#if defined(ESP_PLATFORM) && WITH_WEB_PANEL
  struct RouteContext {
    WebPanelServer* self;
  };

  WebPanelCommandRunner* _runner;
  httpd_handle_t _server;
  httpd_handle_t _redirect_server;
  char _token[33];
  unsigned long _last_activity_ms;
  RouteContext _route_context;
  bool _ota_started;

  static esp_err_t handleIndex(httpd_req_t* req);
  static esp_err_t handleHttpRedirect(httpd_req_t* req);
  static esp_err_t handleApp(httpd_req_t* req);
  static esp_err_t handleStatsPage(httpd_req_t* req);
  static esp_err_t handleLogin(httpd_req_t* req);
  static esp_err_t handleCommand(httpd_req_t* req);
  static esp_err_t handleStats(httpd_req_t* req);
#if defined(WEB_PUBLIC_HEALTH) && WEB_PUBLIC_HEALTH
  static esp_err_t handleHealth(httpd_req_t* req);
#endif
  static esp_err_t handleOtaRedirect(httpd_req_t* req);
  static esp_err_t handleOtaUpload(httpd_req_t* req);

  bool readRequestBody(httpd_req_t* req, char* buffer, size_t buffer_size) const;
  void refreshToken();
  bool isAuthorized(httpd_req_t* req) const;
  void noteActivity();
#else
  WebPanelCommandRunner* _runner;
#endif
};
