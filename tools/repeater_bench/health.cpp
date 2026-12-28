#include "bench.h"
#include <helpers/web/WebHealth.h>
#include <helpers/web/WebPanelStartup.h>
#include <string>

namespace {

struct HealthRunner : WebPanelCommandRunner {
  const char* core = R"({"battery_mv":0,"uptime_secs":86400,"core0_util":3.1,"errors":0,"queue_len":0})";
  const char* radio = R"({"noise_floor":-108,"last_rssi":-92,"last_snr":-4.50,"tx_air_secs":120,"rx_air_secs":900})";
  const char* packets = R"({"recv":5000,"sent":1200,"flood_tx":900,"direct_tx":300,"flood_rx":4000,"direct_rx":1000,"recv_errors":40})";
  const char* wifi = "> ssid:lab status:connected ip:hidden ch:4 rssi:-62(good) tx:10.0dBm";
  const char* lna = "> bypass nf:-75 reprobe:10s";
  std::string calls;
  char reply[WebHealth::kReplySize];
  char out[WebHealth::kJsonSize];

  const char* getWebAdminPassword() const override { return nullptr; }
  void runWebCommand(const char* command, char* result, size_t capacity) override {
    calls += std::string(command) + ";";
    const char* value = "unsupported";
    if (strcmp(command, "stats-core") == 0) value = core;
    if (strcmp(command, "stats-radio") == 0) value = radio;
    if (strcmp(command, "stats-packets") == 0) value = packets;
    if (strcmp(command, "get wifi.status") == 0) value = wifi;
    if (strcmp(command, "get lna.state") == 0) value = lna;
    snprintf(result, capacity, "%s", value);
  }
  size_t render(const char* version = "Ylgr v7.3.4 by RudyWolf", size_t capacity = WebHealth::kJsonSize) {
    return WebHealth::formatJson(*this, version, reply, out, capacity);
  }
};

struct Panel {
  bool https = false, http = false;
  bool fail_https = false, fail_http = false;
  int https_attempts = 0, http_attempts = 0;
  int failed_route = -1, registrations = 0;
  bool isRunning() const { return https; }
  bool isRedirectRunning() const { return http; }
  bool start() {
    ++https_attempts;
    if (fail_https) return false;
    https = true;
    const int routes[] = {0, 1, 2, 3, 4, 5, 6, 7};
    return WebPanelStartup::registerHttps(*this, routes, [this](int index) {
      ++registrations;
      return index != failed_route;
    });
  }
  bool startRedirectServer() { ++http_attempts; http = !fail_http; return http; }
  void stop() { https = http = false; }
};

}  // namespace

TEST(health_schema_and_queries) {
  HealthRunner runner;
  const std::string expected = std::string(R"({"fw":"Ylgr v7.3.4 by RudyWolf","core":)") + runner.core
      + R"(,"radio":)" + runner.radio + R"(,"packets":)" + runner.packets
      + R"(,"wifi":"connected","wifi_rssi":-62,"lna":"bypass"})";
  CHECK(runner.render() == expected.size());
  CHECK(expected == runner.out);
  CHECK(runner.calls == "stats-core;stats-radio;stats-packets;get wifi.status;get lna.state;");
}

TEST(health_full_packet_counters) {
  HealthRunner runner;
  runner.packets = R"({"recv":4294967295,"sent":4294967295,"flood_tx":4294967295,"direct_tx":4294967295,"flood_rx":4294967295,"direct_rx":4294967295,"recv_errors":4294967295})";
  CHECK(strlen(runner.packets) < 160);
  CHECK(runner.render() != 0);
  CHECK(strstr(runner.out, runner.packets) != nullptr);
}

TEST(health_network_name_does_not_override_state) {
  HealthRunner runner;
  runner.wifi = "> ssid:lab status:private rssi:-3 status:connected ip:hidden ch:1 rssi:-83(weak)";
  runner.lna = "> on nf:-110 high:0/16";
  CHECK(runner.render() != 0);
  CHECK(strstr(runner.out, R"("wifi":"connected","wifi_rssi":-83,"lna":"on")") != nullptr);
  CHECK(strstr(runner.out, "private") == nullptr);
  CHECK(strstr(runner.out, "hidden") == nullptr);
  runner.wifi = "> ssid:lab status:connected rssi:-4 status:backoff state:disconnected";
  runner.lna = "> off";
  CHECK(runner.render() != 0);
  CHECK(strstr(runner.out, R"("wifi":"backoff","wifi_rssi":0,"lna":"off")") != nullptr);
}

TEST(health_rejects_malformed_fields) {
  HealthRunner runner;
  runner.core = R"({"uptime_secs":123)";
  runner.radio = R"({"last_snr":nan})";
  runner.packets = R"({"recv":1},"unexpected":{})";
  runner.wifi = "> ssid:lab status:unexpected ip:hidden rssi:-1";
  runner.lna = "> n/a";
  const std::string expected = R"({"fw":"test\"\\\u000a","wifi":"unknown","wifi_rssi":0,"lna":"n/a"})";
  CHECK(runner.render("test\"\\\n") == expected.size());
  CHECK(expected == runner.out);
}

TEST(health_buffer_boundary) {
  HealthRunner runner;
  const std::string version(80, 'a');
  const size_t n = runner.render(version.c_str());
  CHECK(n > version.size());
  CHECK(strstr(runner.out, version.c_str()) != nullptr);
  CHECK(runner.render(version.c_str(), n + 1) == n);
  runner.out[n] = '!';
  CHECK(runner.render(version.c_str(), n) == 0);
  CHECK(runner.out[n] == '!');
  CHECK(runner.render(version.c_str(), 0) == 0);
}

TEST(health_listener_retry_wrap_and_ota) {
  Panel panel;
  WebPanelStartup startup;
  panel.fail_http = true;
  const uint32_t start = UINT32_MAX - 2000U;
  startup.update(panel, true, false, start);
  CHECK(panel.https && !panel.http);
  panel.fail_http = false;
  startup.update(panel, true, false, start + 4999U);
  CHECK(panel.http_attempts == 1);
  startup.update(panel, true, false, start + 5000U);
  CHECK(panel.https && panel.http);
  CHECK(panel.https_attempts == 1 && panel.http_attempts == 2);
  panel.http = false;
  startup.update(panel, true, true, start + 6000U);
  CHECK(panel.https && !panel.http && panel.http_attempts == 2);
}

TEST(health_https_route_failure_rolls_back) {
  for (int failed = 0; failed < 8; ++failed) {
    Panel panel;
    WebPanelStartup startup;
    panel.failed_route = failed;
    startup.update(panel, true, false, 1);
    CHECK(!panel.https && !panel.http);
    CHECK(panel.registrations == failed + 1 && panel.http_attempts == 0);
    panel.failed_route = -1;
    startup.update(panel, true, false, 5000);
    CHECK(panel.https_attempts == 1 && panel.http_attempts == 0);
    startup.update(panel, true, false, 5001);
    CHECK(panel.https && panel.http);
    CHECK(panel.registrations == failed + 1 + 8);
    CHECK(panel.https_attempts == 2 && panel.http_attempts == 1);
  }
}

TEST(health_wifi_reconnect_and_tls_failure) {
  Panel panel;
  WebPanelStartup startup;
  panel.fail_https = true;
  startup.update(panel, true, false, 0);
  CHECK(panel.https_attempts == 1 && panel.http_attempts == 0);
  panel.fail_https = false;
  startup.update(panel, true, false, 1000);
  CHECK(panel.https_attempts == 1);
  startup.update(panel, true, false, 5000);
  CHECK(panel.https && panel.http);
  startup.update(panel, true, false, 5001);
  CHECK(panel.https_attempts == 2 && panel.http_attempts == 1);
  startup.update(panel, false, false, 5100);
  CHECK(!panel.https && !panel.http);
  startup.update(panel, true, false, 5400);
  CHECK(panel.https && panel.http);
  CHECK(panel.https_attempts == 3 && panel.http_attempts == 2);
}

TEST(web_text_body_fragmented) {
  const std::string input = u8"Тест 42";
  char out[80];
  size_t offset = 0;
  const auto receive = [&](char* dst, size_t) {
    *dst = input[offset++];
    return 1;
  };
  CHECK(!WebPanelText::readBody(out, sizeof(out), 0, receive));
  CHECK(!WebPanelText::readBody(out, input.size(), input.size(), receive));
  CHECK(offset == 0);
  CHECK(WebPanelText::readBody(out, input.size() + 1, input.size(), receive));
  CHECK(input == out);
  CHECK(!WebPanelText::readBody(out, sizeof(out), 2, [](char*, size_t) { return 0; }));
}

TEST(web_text_body_rejects_nul) {
  for (size_t pos : {0U, 3U, 6U}) {
    std::string input = "example";
    input[pos] = 0;
    char out[192];
    size_t offset = 0;
    const auto receive = [&](char* dst, size_t len) {
      const size_t count = len > 3 ? 3 : len;
      memcpy(dst, input.data() + offset, count);
      offset += count;
      return static_cast<int>(count);
    };
    CHECK(!WebPanelText::readBody(out, sizeof(out), input.size(), receive));
    CHECK(offset == input.size());
  }
}
