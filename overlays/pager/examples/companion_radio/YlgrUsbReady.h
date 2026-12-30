#pragma once

#include <stdint.h>
#include <stdio.h>

namespace ylgr {
struct UsbStatus {
  const char* version;
  bool oled, ble;
  unsigned pa;
  int sx, power_rc;
};

class UsbReady {
  static constexpr uint32_t kPeriodMs = 30000;
  static constexpr uint32_t kRetryMs = 1000;
  uint32_t last_ms_ = 0;
  uint32_t wait_ms_ = 6000;
  bool startup_ = true;

public:
  template<class Board, class Port, class Snapshot>
  void tick(uint32_t now, Board& board, Port& port, Snapshot snapshot) {
    if (now - last_ms_ < wait_ms_) return;
    last_ms_ = now;
    // The first HWCDC probe can arm the TX interrupt and still return false.
    // Keep retries bounded even with a stalled host or a full TX buffer.
    wait_ms_ = kRetryMs;
    if (now >= kPeriodMs) startup_ = false;
    if (!board.isExternalPowered() || !port) return;

    const UsbStatus s = snapshot();
    char line[128];
    const int n = snprintf(line, sizeof(line),
                           "YLGR_READY %s up=%lu oled=%u ble=%u pa=%u sx=%d power_rc=%d\n",
                           s.version, (unsigned long)(now / 1000U), (unsigned)s.oled,
                           (unsigned)s.ble, s.pa, s.sx, s.power_rc);
    // HWCDC can wait for space even with a zero TX timeout. Never split a line.
    if (n <= 0 || (size_t)n >= sizeof(line) || port.availableForWrite() < n) return;

    // Keep the 30 s boot report, coalescing a late first report within 1 s of it.
    // Once running, never replay missed intervals or restart at millis() wrap.
    wait_ms_ = startup_ && now <= kPeriodMs - kRetryMs ? kPeriodMs - now : kPeriodMs;
    startup_ = false;
    port.write((const uint8_t*)line, (size_t)n);
  }
};
}  // namespace ylgr
