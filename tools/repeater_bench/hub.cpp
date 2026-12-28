#include "bench.h"
#include "YlgrRepeater.h"
#include <Packet.h>
#include <cstring>

namespace {
using namespace ylgr;
struct Controller {
  bool rx = true, busy = false;
  int resets = 0;
  bool isInRecvMode() const { return rx; }
  bool tryResetAGC() {
    if (busy) return false;
    ++resets;
    return true;
  }
};

TEST(hub_tx_retry_is_idle_only_and_wrap_safe) {
  RadioTasks tasks;
  Controller chip;
  const uint32_t start = UINT32_MAX - 4999;
  tasks.noteRx(start, 0);
  tasks.power.record(21, 0, start);
  CHECK(tasks.power.known && tasks.power.accepted == 21 && !tasks.settingsPending(start));
  tasks.power.record(18, -17, start);
  CHECK(!tasks.power.known && tasks.power.error == -17 && tasks.settingsPending(start));
  CHECK(tasks.poll(chip, start + 4999, 0, false, true, false) == RadioTasks::None);
  CHECK(tasks.poll(chip, 0, 0, true, true, false) == RadioTasks::None);
  CHECK(chip.resets == 0);
  chip.busy = true;
  CHECK(tasks.poll(chip, 1, 0, false, true, false) == RadioTasks::None);
  chip.busy = false;
  CHECK(tasks.poll(chip, 2, 0, false, true, false) == RadioTasks::Reset);
  tasks.power.record(18, -3, 2);
  CHECK(tasks.poll(chip, 5001, 0, false, true, false) == RadioTasks::None);
  CHECK(tasks.poll(chip, 5002, 0, false, true, false) == RadioTasks::Reset);
  tasks.power.record(18, 0, 5002);
  CHECK(!tasks.settingsPending(5002) && tasks.power.accepted == 18);
  CHECK(tasks.power.known && tasks.power.failures == 2 && chip.resets == 2);
}

TEST(hub_tx_guard_preserves_short_wait_but_expires_stale_frames) {
  struct Pool {
    int used = 3, slot = 0;
    int getFreeCount() const { return 4 - used; }
    int getOutboundTotal() const { return used; }
    int* removeOutboundByIdx(int i) { CHECK(i == used - 1); return &slot; }
    void free(int* p) { CHECK(p == &slot); --used; }
  } pool;
  TxPowerState power;
  const uint32_t start = UINT32_MAX - 9000;
  power.protectRx(pool, start);
  CHECK(pool.used == 3);
  power.record(21, -1, start);
  power.protectRx(pool, start + 1);
  CHECK(pool.used == 2 && power.dropped == 1);
  power.record(21, -1, start + 5000);
  power.protectRx(pool, start + 9999);
  CHECK(pool.used == 2);
  power.protectRx(pool, start + 10000);
  CHECK(pool.used == 0 && power.dropped == 3);
  power.record(21, 0, start + 10001);
  pool.used = 3;
  power.protectRx(pool, start + 10002);
  CHECK(pool.used == 3 && power.dropped == 3);
}

TEST(hub_tx_publication_requires_exact_value_and_persistence) {
  struct Client {
    unsigned called = 0;
    bool enabled = false, writable = true;
    bool setTxEnabled(bool value) {
      ++called;
      if (!writable) return false;
      enabled = value;
      return true;
    }
  } mqtt;
  CHECK(!strcmp(setTxPublication(mqtt, "on"), "OK") && mqtt.enabled);
  for (const char* bad : {"", "o", "ON", "only", "off!", "on off"}) {
    CHECK(strncmp(setTxPublication(mqtt, bad), "Err", 3) == 0);
  }
  CHECK(mqtt.called == 1 && mqtt.enabled);
  mqtt.writable = false;
  CHECK(strncmp(setTxPublication(mqtt, "off"), "Err", 3) == 0 && mqtt.enabled);
  mqtt.writable = true;
  CHECK(!strcmp(setTxPublication(mqtt, "off"), "OK") && !mqtt.enabled);
}

TEST(hub_watchdog_and_temporary_profile_during_tx) {
  RadioTasks tasks;
  Controller chip;
  const uint32_t t = UINT32_MAX - 1999;
  tasks.schedule(t, 30);
  auto poll = [&](uint32_t age, bool tx = false) {
    return tasks.poll(chip, t + age, 0, tx, false, false);
  };
  CHECK(poll(1999) == RadioTasks::None);
  CHECK(poll(2000, true) == RadioTasks::None); // deadline wraps to zero
  CHECK(poll(2010) == RadioTasks::Temporary);
  CHECK(poll(1202009) == RadioTasks::None);
  CHECK(poll(1202010, true) == RadioTasks::None);
  CHECK(poll(1202011) == RadioTasks::Temporary);
  chip.busy = true;
  CHECK(poll(1802000) == RadioTasks::None);
  chip.busy = false;
  CHECK(poll(1802001) == RadioTasks::Restore);
  CHECK(!tasks.active && !tasks.scheduled && chip.resets == 3);
}

TEST(hub_expired_pending_profile_does_not_flash_back_on) {
  RadioTasks tasks;
  Controller chip;
  tasks.schedule(10, 1);
  CHECK(tasks.poll(chip, 2010, 0, true, false, false) == RadioTasks::None);
  CHECK(tasks.poll(chip, 62010, 0, false, false, false) == RadioTasks::Restore);
  CHECK(!tasks.active && !tasks.scheduled);
}

TEST(hub_watchdog_request_requires_idle_or_fault) {
  RadioTasks tasks;
  Controller chip;
  tasks.noteRx(0, 8);
  CHECK(tasks.poll(chip, 1200000, 9, false, false, false) == RadioTasks::None);
  CHECK(tasks.poll(chip, 2400000, 9, false, true, false) == RadioTasks::None);
  chip.rx = false;
  CHECK(tasks.poll(chip, 2400001, 9, false, false, false) == RadioTasks::None);
  CHECK(tasks.poll(chip, 2400002, 9, true, false, true) == RadioTasks::None);
  CHECK(tasks.poll(chip, 2400003, 9, false, false, true) == RadioTasks::Restore);
  CHECK(chip.resets == 1);
}

TEST(hub_settings_wait_for_active_transmission) {
  RadioTasks tasks;
  Controller chip;
  tasks.configPending = true;
  CHECK(tasks.poll(chip, 0, 0, true, false, false) == RadioTasks::None);
  CHECK(tasks.configPending && chip.resets == 0);
  CHECK(tasks.poll(chip, 1, 0, false, false, false) == RadioTasks::Reset);
  CHECK(chip.resets == 1);
}

TEST(hub_lna_noise_streak_and_reprobe_across_wrap) {
  AutoLna lna;
  const uint32_t tick = UINT32_MAX - 120000;
  for (int i = 0; i < 15; ++i) CHECK(lna.sample(tick - (31-i)*15000U, -81, true) == AutoLna::Keep);
  CHECK(lna.sample(tick - 240000, -82, true) == AutoLna::Keep);
  CHECK(lna.high == 0);
  for (int i = 0; i < 15; ++i) CHECK(lna.sample(tick - (15-i)*15000U, -75, true) == AutoLna::Keep);
  CHECK(lna.sample(tick, -75, true) == AutoLna::Bypass);
  CHECK(lna.remaining(tick) == 300 && lna.bypass);
  CHECK(lna.sample(tick + 299999, -90, true) == AutoLna::Keep);
  CHECK(lna.sample(tick + 300000, -90, true) == AutoLna::Enable);
  CHECK(lna.remaining(tick + 500000) == 0 && !lna.bypass);
  lna.sample(1000000, -70, true);
  lna.sample(1015000, -70, false);
  CHECK(lna.high == 0 && !lna.bypass);
}

TEST(hub_three_alerts_are_independent_and_repeat_only_once) {
  Alerts alerts;
  const uint32_t t = UINT32_MAX - 11999;
  alerts.schedule(AlertKind::Boot, "Старт", 101, t);
  alerts.schedule(AlertKind::Interference, "Помеха", 102, t);
  alerts.schedule(AlertKind::Wifi, "Нет сети", 103, t+1);
  std::vector<std::string> frames;
  auto send = [&](const char* msg, uint32_t ts, bool flood) {
    CHECK(flood);
    frames.push_back(std::to_string(ts) + msg);
  };
  alerts.poll(t+11999, send);
  CHECK(frames.empty());
  alerts.poll(t+12000, send);
  CHECK(frames.size() == 2 && frames[0] == "101Старт" && frames[1] == "102Помеха");
  alerts.poll(t+12001, send);
  alerts.poll(t+90000, send);
  CHECK(frames.size() == 3 && frames[2] == "103Нет сети");
}

TEST(hub_alert_does_not_split_cyrillic) {
  Alerts alerts;
  std::string input(113, 'x');
  input += "Ё";
  auto sent = alerts.schedule(AlertKind::Boot, input.c_str(), 44, 1);
  CHECK(strlen(sent.text) == 113);
  int count = 0;
  alerts.poll(12001, [&](const char* text, uint32_t ts, bool flood) {
    CHECK(flood && ts == 44 && !strcmp(text, sent.text));
    ++count;
  });
  CHECK(count == 1);
}

TEST(hub_wifi_outage_not_intentional_shutdown_or_broker_loss) {
  WifiAlarm a;
  CHECK(!a.poll(0, true, false));
  CHECK(!a.poll(1799999, true, false));
  CHECK(a.poll(1800000, true, false));
  CHECK(!a.poll(30000000, true, false)); // no Wi-Fi since boot
  CHECK(!a.poll(30000001, true, true));
  CHECK(!a.poll(31800001, true, true));
  CHECK(!a.poll(32000000, false, false));
  CHECK(!a.poll(35000000, true, false));
  CHECK(a.poll(36800000, true, false));
  CHECK(!a.poll(38600000, true, false));
}

TEST(hub_trace_and_hop_limit) {
  mesh::Packet p;
  p.payload_len = 8;
  CHECK(!p.validTrace());
  p.payload[8] = 1;
  p.payload_len = 12;
  CHECK(!p.validTrace());
  p.payload_len = 13;
  p.path_len = 2;
  CHECK(p.validTrace());
  p.path_len = 3;
  CHECK(!p.validTrace());
  p.setPathHashSizeAndCount(1,63);
  CHECK(!p.canAppendHop());
  p.setPathHashSizeAndCount(2,31);
  CHECK(p.canAppendHop());
  p.setPathHashSizeAndCount(2,32);
  CHECK(!p.canAppendHop());
  p.setPathHashSizeAndCount(3,21);
  CHECK(!p.canAppendHop());
}
}
