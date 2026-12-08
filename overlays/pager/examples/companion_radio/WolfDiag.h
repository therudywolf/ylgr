#pragma once
// Reset diagnostics: reason of every reset, boot counter, length of the previous run.
// RTC_NOINIT memory survives panic/WDT/brownout/software resets; SPIFFS stores crash history across power loss.
#include <Arduino.h>
#ifdef ESP32
  #include <esp_system.h>
  #include <SPIFFS.h>
#endif

struct WolfDiagRtc {
  uint32_t magic;
  uint32_t boot_count;     // boots since the last power-on
  uint32_t last_uptime_s;  // refreshed every 5 s while running
  uint32_t sleeps;         // Light Sleep cycles in the current run (diagnostics: did a sleep precede the reset?)
  uint32_t batt_secs;      // seconds on battery since the reference point (zeroed while external power is present)
  uint16_t batt_ref_mv;    // battery voltage at the reference point (2 min after external power went away), 0 = none yet
  uint16_t pad2;
  uint8_t  reason_now;     // esp_reset_reason() of this boot (or RST_USB_HOST for raw S3 USB reset 21/22)
  uint8_t  dio1_type;      // GPIO interrupt type of LoRa DIO1, sampled every 2 s (1 = POSEDGE; 4/5 = LEVEL)
  uint8_t  fast_bad;       // consecutive boots that followed a <30 s run and were abnormal (rate-limits SPIFFS crash logs)
  uint8_t  pad;
};

namespace wolfdiag {

constexpr uint32_t kRtcMagic  = 0x57464433UL;    // 'WFD3'
constexpr uint32_t kHistMagic = 0x57464832UL;    // 'WFH2'
constexpr int      kHistMax   = 8;
constexpr uint8_t  RST_USB_HOST = 99;            // ESP32-S3 raw reset 21/22 (USB-UART / USB-JTAG chip reset)

struct History {
  uint32_t magic;
  uint8_t n;
  uint8_t r[kHistMax];   // newest first; r[0] is the current boot
  uint8_t pad[3];
};

extern WolfDiagRtc g_rtc;          // RTC_NOINIT, defined in main.cpp
extern uint32_t g_prev_uptime_s;   // previous run length in seconds, 0 = unknown
extern uint32_t g_prev_sleeps;     // Light Sleep cycles in the previous run, 0 = none/unknown
extern uint32_t g_prev_isr;        // LoRa DIO1 ISR calls in the previous run (an interrupt storm shows up as a huge number)
extern uint8_t g_prev_dio1_type;   // last sampled DIO1 interrupt type of the previous run
extern History g_hist;

inline const char* reasonName(uint8_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "PWR";
    case ESP_RST_EXT:       return "EN";
    case ESP_RST_SW:        return "SW";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "IWDT";
    case ESP_RST_TASK_WDT:  return "TWDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWN";
    case RST_USB_HOST:      return "USB";
    default:                return "?";
  }
}

inline bool reasonBad(uint8_t r) {
  return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT || r == ESP_RST_BROWNOUT;
}

void begin();     // first thing in setup(): RTC counters
void persist();   // load crash history; write SPIFFS ONLY on abnormal reset to prevent flash wear
void logBoot(bool externalPowered);

inline void noteSleep() { g_rtc.sleeps++; }   // call after every Light Sleep wake

inline void tick(uint32_t now_ms) {
  static uint32_t last = 0;
  if (now_ms - last >= 5000UL) {
    last = now_ms;
    g_rtc.last_uptime_s = now_ms / 1000UL;
  }
}

}  // namespace wolfdiag
