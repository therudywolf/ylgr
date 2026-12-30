// Real settings adapters with a fallible, in-memory HubStorage boundary.
// No host Wi-Fi, MQTT transport, filesystem or real identities are used.
#include <Arduino.h>
#include <helpers/HubCopies.h>
#include <map>
#include <string>
#include <vector>

using HubStorage::Record;
struct Disk {
  std::map<Record, std::vector<uint8_t>> files;
  bool readable = true, writable = true;
  unsigned reads = 0, writes = 0;
  void mkdir(const char*) { std::abort(); }
};
#define FILESYSTEM Disk
#define WITH_MQTT_UPLINK 1
#define YLGR_HUB_STORAGE 1
#include <helpers/HubStorage.h>
#include <helpers/TxtDataHelpers.cpp>
#include <helpers/NetworkPrefs.cpp>
#include <helpers/NetworkService.cpp>
#include <helpers/web/WebPrefs.cpp>
#include <helpers/web/WebPanelServer.cpp>
#include <helpers/web/WebService.cpp>
#define YLGR_DEVICE_TLS 1
#include <helpers/mqtt/MQTTPrefs.cpp>
// Only the ESP branch of MQTTUplink implements the real public setters.
#define ESP_PLATFORM 1
#include <helpers/mqtt/MQTTUplink.cpp>

namespace HubStorage {
bool read(Disk& fs, Record id, uint8_t* out, size_t cap, size_t& n) {
  ++fs.reads;
  if (!fs.files.count(id)) return false;
  const auto& file = fs.files.at(id);
  n = file.size();
  if (n > cap) return false;
  if (n) memcpy(out, file.data(), n);
  return fs.readable;  // the caller must discard bytes on late failure
}

bool save(Disk& fs, Record id, const uint8_t* data, size_t n) {
  ++fs.writes;
  if (!fs.writable) return false;
  fs.files[id].assign(data, data + n);
  return true;
}
}

mesh::Identity::Identity() : pub_key{} {}
mesh::LocalIdentity::LocalIdentity() = default;
struct Clock : mesh::RTCClock {
  uint32_t getCurrentTime() override { return 0; }
  void setCurrentTime(uint32_t) override { std::abort(); }
};
bool JWTHelper::createAuthToken(const mesh::LocalIdentity&, const char*, time_t, time_t,
                                char*, size_t, const char*, const char*) { std::abort(); }

static void checkStores(Disk& fs) {
  NetworkPrefs net{};
  WebPrefs web{};
  MQTTPrefs mqtt{};
  assert(!NetworkPrefsStore::load(&fs, net, 2, "ignored", "ignored"));
  assert(!WebPrefsStore::load(&fs, web));
  assert(!MQTTPrefsStore::load(&fs, mqtt));
  assert(!net.magic && !web.magic && !mqtt.magic && !fs.writes);
  // Only an explicit first start creates defaults.
  NetworkPrefsStore::setDefaults(net);
  WebPrefsStore::setDefaults(web);
  MQTTPrefsStore::setDefaults(mqtt);
  assert(!mqtt.enabled_mask && !mqtt.tx_enabled && !net.wifi_ssid[0] && web.web_enabled);
  net.wifi_powersave = 2;
  strcpy(net.wifi_ssid, "fixture");
  web.web_enabled = 0;
  web.web_stats_enabled = 1;
  mqtt.enabled_mask = 3;
  strcpy(mqtt.iata, "ABC");
  assert(NetworkPrefsStore::save(&fs, net) && fs.files.at(Record::Network).size() == 108);
  assert(WebPrefsStore::save(&fs, web) && fs.files.at(Record::Web).size() == 8);
  assert(MQTTPrefsStore::save(&fs, mqtt) && fs.files.at(Record::Mqtt).size() == 288);
  const auto saved = fs.files;
  net.wifi_ssid[0] = 'Z';
  web.web_enabled = 1;
  mqtt.iata[0] = 'Z';
  auto reject = [&] {
    assert(!NetworkPrefsStore::load(&fs, net) && net.wifi_ssid[0] == 'Z');
    assert(!WebPrefsStore::load(&fs, web) && web.web_enabled == 1);
    assert(!MQTTPrefsStore::load(&fs, mqtt) && mqtt.iata[0] == 'Z');
    assert(fs.writes == 3);
  };
  fs.readable = false;
  reject();
  fs.readable = true;
  for (auto& f : fs.files) f.second[0] ^= 1;
  reject();
  fs.files = saved;
  for (auto& f : fs.files) f.second.pop_back();
  reject();
  fs.files.at(Record::Mqtt).resize(offsetof(MQTTPrefs, owner_public_key));
  reject();
  fs.files = saved;
}

static void checkWifiWeb(Disk& fs) {
  NetworkService wifi;
  WebService web;
  auto begin = [&] {
    const unsigned before = fs.writes;
    wifi.begin(&fs, 2, "ignored", "ignored");
    web.begin(&fs);
    assert(fs.writes == before);
  };
  auto reject = [&] {
    const unsigned before = fs.writes;
    assert(!wifi.prefsReady() && !web.prefsReady() && !web.isWebEnabled() && !web.isWebStatsEnabled());
    assert(!wifi.setWifiSSID("ignored") && !wifi.setWifiPassword("ignored") && !wifi.setWifiPowerSave("none"));
    assert(!web.setWebEnabled(true) && !web.setWebStatsEnabled(true));
    assert(fs.writes == before);
  };
  fs.readable = false;
  begin();
  reject();
  fs.readable = true;
  begin();
  assert(wifi.prefsReady() && web.prefsReady() && !web.isWebEnabled() && web.isWebStatsEnabled());
  assert(!strcmp(wifi.getWifiSSID(), "fixture") && fs.files.at(Record::Network)[4] == 2);
  assert(!wifi.setWifiSSID(std::string(33, 'X').c_str()) && !wifi.setWifiPassword(std::string(65, 'X').c_str()));
  const auto saved = fs.files;
  fs.writable = false;
  assert(!wifi.setWifiSSID("discard") && !wifi.setWifiPassword("discard"));
  assert(!web.setWebEnabled(true) && !web.setWebStatsEnabled(false));
  assert(!strcmp(wifi.getWifiSSID(), "fixture") && !web.isWebEnabled() && web.isWebStatsEnabled());
  assert(saved == fs.files);
  fs.writable = true;
  assert(wifi.setWifiSSID("updated") && web.setWebEnabled(true));
  assert(fs.files.at(Record::Network)[41] == 0 && web.isWebStatsEnabled());
  fs.readable = false;
  begin();
  reject();
  fs.readable = true;
  begin();
  assert(!strcmp(wifi.getWifiSSID(), "updated") && web.isWebEnabled());
}

static void checkMqtt(Disk& fs) {
  Clock clock;
  mesh::LocalIdentity identity;
  MQTTUplink mqtt(clock, identity);
  auto reject = [&] {
    const unsigned before = fs.writes;
    assert(!mqtt.prefsReady() && !mqtt.isRunning() && !mqtt.isActive());
    assert(!mqtt.setTxEnabled(false) && !mqtt.setPacketsEnabled(false) && !mqtt.setEndpointEnabled(1, false));
    assert(fs.writes == before);
  };
  const unsigned before = fs.writes;
  fs.readable = false;
  mqtt.begin(&fs);
  reject();
  fs.readable = true;
  mqtt.begin(&fs);
  assert(fs.writes == before && mqtt.prefsReady() && mqtt.isActive());
  const auto saved = fs.files;
  fs.writable = false;
  const std::string marker(64, 'a');
  assert(!mqtt.setEndpointEnabled(1, false) && !mqtt.setTxEnabled(true));
  assert(!mqtt.setPacketsEnabled(false) && !mqtt.setStatusEnabled(false) && !mqtt.setRawEnabled(true));
  assert(!mqtt.setOwnerEmail("fixture") && !mqtt.setOwnerPublicKey(marker.c_str()) && !mqtt.setIata("DEF"));
  assert(mqtt.isEndpointEnabled(1) && !mqtt.isTxEnabled() && !mqtt.isRawEnabled());
  assert(mqtt.isPacketsEnabled() && mqtt.isStatusEnabled() && !strcmp(mqtt.getIata(), "ABC"));
  assert(!mqtt.getOwnerEmail()[0] && !mqtt.getOwnerPublicKey()[0] && fs.files == saved);
  fs.writable = true;
  assert(!mqtt.setOwnerPublicKey((marker.substr(1) + "!").c_str()) && !mqtt.getOwnerPublicKey()[0]);
  assert(mqtt.setTxEnabled(true) && mqtt.setIata("def") && mqtt.setOwnerPublicKey(marker.c_str()));
  fs.readable = false;
  mqtt.begin(&fs);
  reject();
  const unsigned reads = fs.reads;
  fs.readable = true;
  fakeMillis = 4999;
  mqtt.loop({});
  assert(fs.reads == reads && !mqtt.isRunning());
  fakeMillis = 5000;
  mqtt.loop({});
  assert(fs.reads == reads + 1 && mqtt.isRunning() && mqtt.isTxEnabled());
  assert(!strcmp(mqtt.getIata(), "DEF") && !strcmp(mqtt.getOwnerPublicKey(), std::string(64, 'A').c_str()));
}

int main() {
  Disk fs;
  checkStores(fs);
  checkWifiWeb(fs);
  checkMqtt(fs);
  puts("PASS Wi-Fi/web/MQTT settings, read and write failures, MQTT retry after 5 s");
}
