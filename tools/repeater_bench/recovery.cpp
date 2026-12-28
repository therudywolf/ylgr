#include "bench.h"
#include "YlgrRepeater.h"
#include <helpers/YlgrWifi.h>
#include <helpers/mqtt/BrokerSession.h>
#include <helpers/web/WebPanelStartup.h>
#include <iostream>

namespace {
// Virtual time. Model only the AP, DHCP events, listeners and the MQTT peer.
// Retry and liveness state below are the same classes the firmware calls.
struct Listeners {
  bool tls = false, http = false;
  unsigned starts = 0, stops = 0, httpAttempts = 0;
  bool isRunning() const { return tls; }
  bool isRedirectRunning() const { return http; }
  void stop() { if (tls || http) ++stops; tls = http = false; }
  bool start() { ++starts; return tls = true; }
  bool startRedirectServer() { return http = (++httpAttempts != 2); }
};

TEST(recovery_router_restart_dhcp_and_broker_outage) {
  using namespace YlgrWifi;
  using MQTT = mqtt_uplink::BrokerSession;
  Retry sta;
  WebPanelStartup web;
  Listeners sockets;
  MQTT broker;
  ylgr::WifiAlarm alarm;
  const uint32_t base = UINT32_MAX - 9000;
  unsigned attempts = 0;
  bool online = false;
  auto record = [&](uint32_t t, const char* event) {
    std::cout << "TRACE\t" << t << '\t' << event << '\t' << online << '\t'
              << sockets.tls << '\t' << sockets.http << '\t' << broker.connected()
              << '\t' << attempts << '\n';
  };
  auto step = [&](uint32_t t, Link event, bool driver, bool clockReady) {
    const auto now = base + t;
    const auto link = confirmedLink(event, driver);
    if (sta.poll(now, link, false) == Action::Connect) ++attempts;
    online = link == Link::Online;
    CHECK(!alarm.poll(now, true, online));
    web.update(sockets, online, false, now);
    return broker.poll(now, online && clockReady, false, true);
  };
  CHECK(step(0, Link::Pending, false, false) == MQTT::Action::None);
  record(0, "Первое подключение к Wi-Fi");
  CHECK(step(1000, Link::Online, true, true) == MQTT::Action::Start);
  broker.onConnected();
  CHECK(sockets.http && sockets.tls && broker.connected());
  record(1000, "Адрес получен, брокер подключён");
  // AP down. A stale WL_CONNECTED must not keep the service up.
  CHECK(step(2000, Link::Failed, true, true) == MQTT::Action::Stop);
  CHECK(!sockets.http && !sockets.tls && !broker.connected());
  CHECK(attempts == 2 && sta.failures() == 0);
  record(2000, "Роутер отключён, повтор на прежнем профиле");
  for (uint32_t t = 5000; t <= 14000; t += 3000)
    CHECK(step(t, Link::Failed, false, false) == MQTT::Action::None);
  CHECK(sta.cooling() && attempts == 5);
  record(14000, "Четыре попытки без ответа, пауза 25 с");
  CHECK(step(38999, Link::Pending, false, false) == MQTT::Action::None);
  CHECK(attempts == 5);
  CHECK(step(39000, Link::Pending, false, false) == MQTT::Action::None);
  CHECK(attempts == 6);
  record(39000, "Новая попытка после паузы");
  CHECK(step(43000, Link::Pending, true, false) == MQTT::Action::None);
  CHECK(!sockets.tls);
  record(43000, "Роутер доступен, ожидание DHCP");
  CHECK(step(44500, Link::Online, true, false) == MQTT::Action::None);
  CHECK(sockets.tls && !sockets.http); // first HTTP bind after reconnect fails
  record(44500, "Адрес получен, HTTPS доступен, порт HTTP занят");
  CHECK(step(49500, Link::Online, true, true) == MQTT::Action::Start);
  CHECK(sockets.http && sockets.tls);
  record(49500, "Повтор HTTP успешен, подключение к брокеру");
  broker.onFailure();
  CHECK(step(50000, Link::Online, true, true) == MQTT::Action::Stop);
  record(50000, "Брокер недоступен, локальная панель работает");
  CHECK(step(60000, Link::Online, true, true) == MQTT::Action::Start);
  broker.onConnected();
  record(60000, "Брокер подтвердил подключение");
  CHECK(step(300000, Link::Online, true, true) == MQTT::Action::None);
  CHECK(broker.connected() && sockets.http && sockets.tls);
  CHECK(attempts == 6 && sockets.starts == 2 && sockets.stops == 1);
  record(300000, "Контроль через 5 минут от начала");
}
}
