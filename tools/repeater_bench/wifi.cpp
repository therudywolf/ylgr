#include "bench.h"
#include <helpers/YlgrWifi.h>

namespace {
using YlgrWifi::Action;
using YlgrWifi::Link;
using YlgrWifi::Retry;
using YlgrWifi::Scan;

// Inject four explicit failures and return the time the radio was turned off.
uint32_t exhaustProfiles(Retry& wifi, uint32_t now) {
  for (uint8_t i = 0; i < 4; ++i) {
    CHECK(wifi.profile() == i);
    CHECK(wifi.failures() == i);
    CHECK(wifi.poll(now + 2999, Link::Failed, false) == Action::Wait);
    now += 3000;
    CHECK(wifi.poll(now, Link::Failed, false) == (i == 3 ? Action::PowerDown : Action::Connect));
  }
  CHECK(wifi.cooling());
  return now;
}
}  // namespace

TEST(wifi_router_restart_reuses_last_good_profile) {
  Retry wifi;
  CHECK(wifi.poll(1000, Link::Pending, false) == Action::Connect);
  CHECK(wifi.poll(4000, Link::Failed, false) == Action::Connect);
  CHECK(wifi.poll(7000, Link::Failed, false) == Action::Connect);
  CHECK(wifi.profile() == 2);
  CHECK(wifi.poll(8300, Link::Online, false) == Action::KeepAlive);
  CHECK(wifi.poll(60000, Link::Failed, false) == Action::Connect);
  CHECK(wifi.profile() == 2 && wifi.failures() == 0);
  CHECK(wifi.poll(63000, Link::Failed, false) == Action::Connect);
  CHECK(wifi.profile() == 3);
  CHECK(wifi.poll(66000, Link::Failed, false) == Action::Connect);
  CHECK(wifi.profile() == 0);
  CHECK(wifi.poll(69000, Link::Failed, false) == Action::Connect);
  CHECK(wifi.profile() == 1);
  CHECK(wifi.poll(72000, Link::Failed, false) == Action::PowerDown);
  CHECK(wifi.poll(96999, Link::Pending, false) == Action::Wait);
  CHECK(wifi.poll(97000, Link::Pending, false) == Action::Connect);
  CHECK(wifi.profile() == 2 && wifi.failures() == 0);
  CHECK(wifi.poll(98500, Link::Online, false) == Action::KeepAlive);
  CHECK(wifi.level() == 0);
}

TEST(wifi_zero_tick_and_slow_dhcp_after_reassociation) {
  Retry wifi;
  CHECK(wifi.poll(0, Link::Pending, false) == Action::Connect);
  CHECK(wifi.poll(0, Link::Pending, false) == Action::Wait);
  CHECK(wifi.poll(1500, Link::Failed, false) == Action::Wait);
  CHECK(wifi.poll(3000, Link::Pending, false) == Action::Wait);
  CHECK(wifi.poll(17999, Link::Pending, false) == Action::Wait);
  CHECK(wifi.poll(18000, Link::Pending, false) == Action::Connect);
  CHECK(wifi.profile() == 1);
  CHECK(wifi.poll(35000, Link::Online, false) == Action::KeepAlive);
}

TEST(wifi_status_requires_both_driver_and_ip_event) {
  CHECK(YlgrWifi::confirmedLink(Link::Online, true) == Link::Online);
  CHECK(YlgrWifi::confirmedLink(Link::Online, false) == Link::Pending);
  CHECK(YlgrWifi::confirmedLink(Link::Failed, true) == Link::Failed);
  CHECK(YlgrWifi::confirmedLink(Link::Pending, true) == Link::Pending);
}

TEST(wifi_backoff_wraps_to_exact_zero_and_caps_at_five_minutes) {
  Retry wifi;
  uint32_t now = UINT32_MAX - 36999;
  CHECK(wifi.poll(now, Link::Pending, false) == Action::Connect);
  const uint32_t expected[] = {25000, 60000, 120000, 300000, 300000};
  for (uint32_t delay : expected) {
    now = exhaustProfiles(wifi, now);
    CHECK(wifi.cooldownMs() == delay);
    CHECK(wifi.beginScan(false, false) == Scan::Temporary);
    now += delay;
    if (delay == 25000) CHECK(now == 0);
    CHECK(wifi.poll(now - 1, Link::Pending, false) == Action::Wait);
    CHECK(wifi.poll(now, Link::Pending, false) == Action::Connect);
  }
  CHECK(wifi.level() == 3);
  wifi.reset();
  CHECK(wifi.level() == 0 && !wifi.cooling());
  CHECK(wifi.poll(now, Link::Pending, false) == Action::Connect);
  exhaustProfiles(wifi, now);
  CHECK(wifi.cooldownMs() == 25000);
  wifi.reset();
  CHECK(wifi.poll(now + 12001, Link::Pending, false) == Action::Connect);
}

TEST(wifi_keepalive_and_attempt_cross_rollover) {
  Retry wifi;
  CHECK(wifi.poll(UINT32_MAX - 3999, Link::Pending, false) == Action::Connect);
  CHECK(wifi.poll(0, Link::Online, false) == Action::KeepAlive);
  CHECK(wifi.poll(0, Link::Online, false) == Action::Wait);
  CHECK(wifi.poll(29999, Link::Online, false) == Action::Wait);
  CHECK(wifi.poll(30000, Link::Online, false) == Action::KeepAlive);
  CHECK(wifi.poll(UINT32_MAX - 999, Link::Failed, false) == Action::Connect);
  CHECK(wifi.poll(1999, Link::Failed, false) == Action::Wait);
  CHECK(wifi.poll(2000, Link::Failed, false) == Action::Connect);
}

TEST(wifi_scan_retries_interrupted_profile_only) {
  Retry wifi;
  CHECK(wifi.poll(10, Link::Pending, false) == Action::Connect);
  CHECK(wifi.poll(3010, Link::Failed, false) == Action::Connect);
  CHECK(wifi.beginScan(true, false) == Scan::Interrupt);
  CHECK(wifi.poll(4700, Link::Failed, false) == Action::Connect);
  CHECK(wifi.profile() == 1 && wifi.failures() == 1);
  CHECK(wifi.poll(6000, Link::Online, false) == Action::KeepAlive);
  CHECK(wifi.beginScan(true, true) == Scan::KeepConnection);
  CHECK(wifi.poll(8000, Link::Online, false) == Action::Wait);
}

TEST(wifi_manual_power_does_not_replace_proven_profile) {
  Retry wifi;
  CHECK(wifi.poll(20, Link::Pending, false) == Action::Connect);
  CHECK(wifi.poll(3020, Link::Failed, false) == Action::Connect);
  CHECK(wifi.poll(4100, Link::Online, false) == Action::KeepAlive);
  CHECK(wifi.poll(15000, Link::Failed, true) == Action::Connect);
  CHECK(wifi.poll(18000, Link::Failed, true) == Action::Connect);
  CHECK(wifi.poll(19400, Link::Online, true) == Action::KeepAlive);
  wifi.reset();
  CHECK(wifi.poll(20000, Link::Pending, false) == Action::Connect);
  CHECK(wifi.profile() == 1);
}

TEST(wifi_txpower_validates_entire_argument) {
  int8_t power = 0;
  CHECK(YlgrWifi::parseTxPower("8.5", power) && power == 34);
  CHECK(YlgrWifi::parseTxPower(" 18.25 ", power) && power == 73);
  CHECK(YlgrWifi::parseTxPower("19.5", power) && power == 78);
  const char* invalid[] = {nullptr, "", " ", "8.49", "19.51", "nan", "inf", "18junk", "autoX"};
  for (const char* value : invalid) {
    CHECK(!YlgrWifi::parseTxPower(value, power));
    CHECK(power == 78);
  }
  CHECK(YlgrWifi::parseTxPower(" auto ", power) && power == 0);
}
