#include "bench.h"
#include <helpers/mqtt/BrokerSession.h>
#include "stubs/PrefsFS.h"
#include <cstdio>

#define WITH_MQTT_UPLINK 1
#define FILESYSTEM PrefsFS
using File = PrefsFS::Handle;
#include <helpers/mqtt/MQTTPrefs.cpp>

void StrHelper::strncpy(char* dest, const char* src, size_t size) {
  std::snprintf(dest, size, "%s", src);
}

namespace {
using Session = mqtt_uplink::BrokerSession;
using Action = Session::Action;

MQTTPrefs settings(bool tx) {
  MQTTPrefs prefs;
  MQTTPrefsStore::setDefaults(prefs);
  prefs.tx_enabled = tx;
  prefs.status_enabled = !tx;
  std::strcpy(prefs.iata, "ABC");
  return prefs;
}

void checkStored(PrefsFS& fs, bool tx) {
  MQTTPrefs loaded;
  CHECK(MQTTPrefsStore::load(&fs, loaded));
  CHECK(loaded.tx_enabled == tx && loaded.status_enabled == !tx);
  CHECK(!std::strcmp(loaded.iata, "ABC"));
  CHECK(!fs.opened);
}

TEST(mqtt_prefs_format_defaults_and_legacy) {
  PrefsFS fs;
  MQTTPrefs prefs;
  CHECK(!MQTTPrefsStore::load(&fs, prefs));
  CHECK(prefs.status_enabled && !prefs.tx_enabled && prefs.packets_enabled);
  CHECK(prefs.enabled_mask == 1 && prefs.status_interval_ms == 300000);
  CHECK(fs.files.empty());
  prefs = settings(true);
  prefs.enabled_mask = 0xff;
  prefs.status_interval_ms = 42;
  prefs.legacy_wifi_powersave = 3;
  const std::string raw(reinterpret_cast<const char*>(&prefs), sizeof(prefs));
  CHECK(MQTTPrefsStore::save(&fs, prefs));
  CHECK(fs.files.size() == 1 && fs.files.at("/mqtt_prefs") == raw);
  fs.files.at("/mqtt_prefs").resize(offsetof(MQTTPrefs, owner_public_key));
  checkStored(fs, true);
  CHECK(MQTTPrefsStore::load(&fs, prefs));
  CHECK(prefs.enabled_mask == 7 && prefs.status_interval_ms == 300000);
  CHECK(prefs.legacy_wifi_powersave == 0 && !prefs.owner_public_key[0]);
  fs.files.at("/mqtt_prefs") = "bad";
  CHECK(!MQTTPrefsStore::load(&fs, prefs));
  CHECK(MQTTPrefsStore::load(&fs, prefs));
  CHECK(prefs.status_enabled && !prefs.tx_enabled);
}

TEST(mqtt_prefs_failed_write_verify_and_rename) {
  for (auto fault : {PrefsFS::NoSpace, PrefsFS::ShortWrite, PrefsFS::BadWrite,
                     PrefsFS::ShortRead, PrefsFS::MoveOld, PrefsFS::Install, PrefsFS::Rollback}) {
    PrefsFS fs;
    CHECK(MQTTPrefsStore::save(&fs, settings(true)));
    const auto old = fs.files.at("/mqtt_prefs");
    fs.fault = fault;
    CHECK(!MQTTPrefsStore::save(&fs, settings(false)));
    CHECK(fs.files.size() == 1 && fs.files.begin()->second == old);
    if (fault == PrefsFS::Rollback) checkStored(fs, true);  // Restore itself still fails.
    fs.fault = PrefsFS::None;
    checkStored(fs, true);
    CHECK(fs.files.at("/mqtt_prefs") == old);
    CHECK(MQTTPrefsStore::save(&fs, settings(false)));
    checkStored(fs, false);
  }
}

TEST(mqtt_prefs_power_cut_and_reboot) {
  // Stop after write, after moving the old file, and after installing the new one.
  for (int step = 1; step <= 3; ++step) {
    PrefsFS fs;
    CHECK(MQTTPrefsStore::save(&fs, settings(true)));
    fs.cutAfter = step;
    try {
      MQTTPrefsStore::save(&fs, settings(false));
      CHECK(false);
    } catch (const PrefsFS::PowerCut&) {}
    PrefsFS reboot;
    reboot.files = fs.files;
    checkStored(reboot, step < 3);
    CHECK(reboot.files.size() == 1 && reboot.exists("/mqtt_prefs"));
    checkStored(reboot, step < 3);
  }
}

TEST(mqtt_prefs_read_fault_and_stale_backup) {
  PrefsFS fs;
  CHECK(MQTTPrefsStore::save(&fs, settings(true)));
  const auto old = fs.files;
  fs.fault = PrefsFS::ShortRead;
  MQTTPrefs loaded;
  CHECK(!MQTTPrefsStore::load(&fs, loaded));
  CHECK(fs.files == old);
  fs.fault = PrefsFS::Cleanup;
  CHECK(MQTTPrefsStore::save(&fs, settings(false)));
  CHECK(fs.files.size() == 2);
  checkStored(fs, false);
  CHECK(!MQTTPrefsStore::save(&fs, settings(true)));
  checkStored(fs, false);
  fs.files.at("/mqtt_prefs")[0] ^= 1;
  fs.fault = PrefsFS::None;
  checkStored(fs, true);
  CHECK(fs.files == old);
}

TEST(mqtt_prefs_transient_read_blocks_tx_changes_and_stale_enable) {
  PrefsFS fs;
  MQTTPrefs live;
  CHECK(MQTTPrefsStore::save(&fs, settings(true)));
  const auto original = fs.files;
  fs.fault = PrefsFS::ShortRead;
  CHECK(!MQTTPrefsStore::load(&fs, live) && !MQTTPrefsStore::ready(live));
  CHECK(!MQTTPrefsStore::setTx(&fs, live, false));
  CHECK(!MQTTPrefsStore::setTx(&fs, live, true));
  CHECK(fs.files == original);
  fs.fault = PrefsFS::None;
  CHECK(MQTTPrefsStore::load(&fs, live) && live.tx_enabled);
  fs.fault = PrefsFS::ShortWrite;
  CHECK(!MQTTPrefsStore::setTx(&fs, live, false) && live.tx_enabled);
  CHECK(fs.files == original);
  fs.fault = PrefsFS::Cleanup;
  CHECK(MQTTPrefsStore::setTx(&fs, live, false) && !live.tx_enabled);
  CHECK(fs.files.size() == 2);
  fs.fault = PrefsFS::MissingReadHandle;
  CHECK(!MQTTPrefsStore::load(&fs, live));
  CHECK(!live.tx_enabled && !MQTTPrefsStore::ready(live));
  fs.fault = PrefsFS::None;
  CHECK(MQTTPrefsStore::load(&fs, live) && !live.tx_enabled);
  CHECK(!std::strcmp(live.iata, "ABC") && !live.status_enabled);
}

TEST(mqtt_wifi_loss_and_recovery) {
  Session broker;
  CHECK(broker.poll(0, false, false, true) == Action::None);
  CHECK(broker.poll(1, true, false, true) == Action::Start);
  CHECK(broker.connecting());
  broker.onConnected();
  CHECK(broker.connected());
  CHECK(broker.poll(2, true, false, true) == Action::None);
  CHECK(broker.poll(3, false, false, true) == Action::Stop);
  CHECK(!broker.connected());
  broker.onFailure();  // Callback during stop.
  CHECK(broker.poll(4, false, false, true) == Action::None);
  CHECK(broker.poll(5, true, false, true) == Action::Start);
  broker.onConnected();
  CHECK(broker.connected());
}

TEST(mqtt_wifi_loss_during_connect) {
  Session broker;
  CHECK(broker.poll(0, true, false, true) == Action::Start);
  CHECK(broker.poll(1, false, false, false) == Action::Stop);
  broker.onConnected();
  CHECK(!broker.connecting() && !broker.connected());
  CHECK(broker.poll(2, true, false, true) == Action::Start);
}

TEST(mqtt_double_error_and_retry_at_wrap) {
  Session broker;
  const uint32_t failure = UINT32_MAX - 9999u;
  CHECK(broker.poll(failure - 1, true, false, true) == Action::Start);
  broker.onFailure();  // ERROR, then DISCONNECTED for the same attempt.
  broker.onFailure();
  CHECK(broker.poll(failure, true, false, true) == Action::Stop);
  broker.onFailure();
  broker.onConnected();
  CHECK(broker.waiting());
  CHECK(broker.poll(UINT32_MAX, true, false, true) == Action::None);
  CHECK(broker.poll(0, true, false, true) == Action::Start);
}

TEST(mqtt_start_failure_backoff_and_success_reset) {
  Session broker;
  uint32_t now = UINT32_MAX - 100u;
  CHECK(broker.poll(now, true, false, true) == Action::Start);
  const uint32_t delays[] = {10000, 20000, 40000, 80000, 160000, 300000, 300000};
  for (uint32_t delay : delays) {
    broker.startFailed(now);
    CHECK(broker.waiting());
    CHECK(broker.poll(now + 1, true, false, true) == Action::None);
    now += delay;
    CHECK(broker.poll(now - 1, true, false, true) == Action::None);
    CHECK(broker.poll(now, true, false, true) == Action::Start);
  }
  broker.onConnected();
  CHECK(broker.poll(now, true, false, true) == Action::None);
  broker.onFailure();
  CHECK(broker.poll(now, true, false, true) == Action::Stop);
  CHECK(broker.poll(now + 9999, true, false, true) == Action::None);
  CHECK(broker.poll(now + 10000, true, false, true) == Action::Start);
}

TEST(mqtt_connect_timeout_releases_second_broker) {
  Session first, second;
  const uint32_t start = UINT32_MAX - 20000u;
  const uint32_t timeout = start + Session::kConnectTimeoutMs;
  CHECK(first.poll(start, true, false, true) == Action::Start);
  CHECK(second.poll(start, true, false, !first.connecting()) == Action::None);
  CHECK(first.poll(timeout - 1, true, false, false) == Action::None);
  CHECK(first.poll(timeout, true, false, false) == Action::Stop);
  CHECK(first.waiting());
  CHECK(second.poll(timeout + 1, true, false, !first.connecting()) == Action::Start);
  CHECK(first.poll(timeout + 10000, true, false, !second.connecting()) == Action::None);
  second.onConnected();
  CHECK(first.poll(timeout + 10001, true, false, !second.connecting()) == Action::Start);
}

TEST(mqtt_token_refresh_and_ack_at_timeout) {
  Session broker;
  CHECK(broker.poll(0, true, false, true) == Action::Start);
  broker.onConnected();
  CHECK(broker.poll(Session::kConnectTimeoutMs, true, false, false) == Action::None);
  CHECK(broker.connected());
  CHECK(broker.poll(3300000, true, true, true) == Action::Stop);
  broker.onFailure();
  CHECK(broker.poll(3300001, true, false, true) == Action::Start);
}

TEST(mqtt_reconnecting_peer_cannot_delay_status) {
  Session stable, peer;
  const uint32_t start = UINT32_MAX - 100000u;
  const uint32_t period = 300000;
  CHECK(stable.poll(start, true, false, true) == Action::Start);
  stable.onConnected();
  CHECK(stable.takeStatusSlot(start, true, period));
  CHECK(peer.poll(start, true, false, true) == Action::Start);
  peer.onConnected();
  CHECK(peer.takeStatusSlot(start, true, period));
  for (uint32_t seconds = 10; seconds <= 1200; seconds += 10) {
    const uint32_t now = start + seconds * 1000;
    if (seconds % 240 == 230) {
      peer.onFailure();
      CHECK(peer.poll(now, true, false, true) == Action::Stop);
    } else if (seconds % 240 == 0) {
      CHECK(peer.poll(now, true, false, true) == Action::Start);
      peer.onConnected();
    } else {
      CHECK(peer.poll(now, true, false, true) == Action::None);
    }
    CHECK(peer.takeStatusSlot(now, true, period) == (seconds % 240 == 0));
    CHECK(stable.takeStatusSlot(now, true, period) == (seconds % 300 == 0));
  }
}

TEST(mqtt_manual_status_and_disabled_periodic_updates) {
  Session broker;
  CHECK(broker.poll(0, true, false, true) == Action::Start);
  CHECK(!broker.takeStatusSlot(0, false, 300000, true));
  broker.onConnected();
  CHECK(broker.takeStatusSlot(0, false, 300000));
  CHECK(!broker.takeStatusSlot(300000, false, 300000));
  CHECK(broker.takeStatusSlot(310000, false, 300000, true));
  CHECK(!broker.takeStatusSlot(609999, true, 300000));
  CHECK(broker.takeStatusSlot(610000, true, 300000));
}
}  // namespace
