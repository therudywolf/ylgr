#include "bench.h"
#include <helpers/mqtt/BrokerSession.h>

namespace {
using Session = mqtt_uplink::BrokerSession;
using Action = Session::Action;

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
