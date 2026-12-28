#pragma once

#include <stddef.h>
#include <stdint.h>

// Keep HTTPS available when the HTTP redirect/health listener needs a retry.
class WebPanelStartup {
  bool retry_pending = false;
  uint32_t failed_at = 0;

public:
  // A live listener with a missing handler (notably /login) is not ready.
  template <typename Panel, typename Route, size_t N, typename Register>
  static bool registerHttps(Panel& panel, const Route (&routes)[N], Register bindRoute) {
    for (const auto& route : routes) {
      if (!bindRoute(route)) {
        panel.stop();
        return false;
      }
    }
    return true;
  }

  template <typename Panel>
  void update(Panel& panel, bool enabled, bool suspended, uint32_t now) {
    if (!enabled) {
      panel.stop();
      retry_pending = false;
      return;
    }
    if (suspended || (retry_pending && now - failed_at < 5000U)) return;
    if (panel.isRunning() && panel.isRedirectRunning()) return;

    const bool https_ready = panel.isRunning() || panel.start();
    retry_pending = !https_ready || !panel.startRedirectServer();
    if (retry_pending) failed_at = now;
  }
};
