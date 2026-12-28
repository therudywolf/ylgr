// Run via pair_flow.py. The .inc files come from the two firmware overlays.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#include "YlgrHub.h"
#include "YlgrPendingRequest.h"

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)
#define MESH_DEBUG_PRINTLN(...) ((void)0)
using Frame = std::vector<uint8_t>;
constexpr int TXT_TYPE_CLI_DATA = 1, TXT_TYPE_PLAIN = 0, PAYLOAD_TYPE_TXT_MSG = 2;
constexpr int ADV_TYPE_REPEATER = 2, MSG_SEND_FAILED = -1;
constexpr auto sample = u8"Проверка связи · Ёж";

struct Clock {
  uint32_t now = UINT32_MAX - 1000, stamp = 0x12345678;
  uint32_t millis() const { return now; }
  Clock* getRTCClock() { return this; }
  Clock* getRNG() { return this; }
  uint32_t getCurrentTime() const { return stamp; }
  uint32_t getCurrentTimeUnique() { return ++stamp; }
  void random(uint8_t* p, size_t n) { memset(p, 1, n); }
};

namespace hub {
#include "hub.inc"
static_assert(sizeof(RepeaterStats) == 56);

struct ClientInfo {
  uint32_t last_timestamp = 0, last_activity = 0;
  uint8_t permissions = 0;
  bool isAdmin() const { return (permissions & 3) == 3; }
};

struct SimpleMeshTables {
  int getNumDirectDups() { return 12; }
  int getNumFloodDups() { return 34; }
};

struct MyMesh : Clock {
  uint8_t reply_data[80]{};
  ClientInfo user;
  SimpleMeshTables tables;
  SimpleMeshTables* getTables() { return &tables; }
  uint32_t uptime_millis = 76543987;
  uint16_t _err_flags = 0x8123;
  int getBatteryMilliVolts(bool) { return 3975; }
  int getTotalAirTime() { return 12345; }
  int getReceiveAirTime() { return 67890; }
  int getNumSentFlood() { return 90123; }
  int getNumSentDirect() { return 65432; }
  int getNumRecvFlood() { return 100; }
  int getNumRecvDirect() { return 200; }
  struct Sensors {
    float getLastRSSI() { return -98; }
    float getLastSNR() { return -7.25f; }
    int getNoiseFloor() { return -119; }
    int getOutboundTotal() { return 9; }
    uint32_t getPacketsRecv() { return 0x81234567; }
    uint32_t getPacketsSent() { return 0x23456789; }
    int getPacketsRecvErrors() { return 31; }
  } radio_driver, *_mgr = &radio_driver, *_radio = &radio_driver;
  struct Network {
    void formatWifiStatusReply(char* out, size_t n) { snprintf(out, n, "%s", sample); }
  } network;

  int handleRequest(ClientInfo*, uint32_t, uint8_t*, size_t);
  Frame status(uint32_t tag, uint8_t type) {
    int n = handleRequest(&user, tag, &type, 1);
    CHECK(n == 60);
    return Frame(reply_data, reply_data + n);
  }
  int loginReply(ClientInfo* client) {
#include "login.inc"
  }
  void handleCommand(uint32_t, char* command, char* reply) {
    *reply = 0;
#include "cli_command.inc"
  }
  Frame receiveCli(Frame request) {
    auto* client = &user;
    const int type = PAYLOAD_TYPE_TXT_MSG;
    const size_t len = request.size();
    request.push_back(0);  // spare byte for the receiver's terminator
    auto* data = request.data();
#include "cli.inc"
    return {};
  }
};
#include "status.inc"
#undef REQ_TYPE_GET_STATUS
}  // namespace hub

namespace pager {
#include "pager.inc"
enum class UIEventType { ack };
enum class HomePage { HUB };
enum { SUB_NONE, SUB_HUB_MENU, SUB_HUB_CLI };
struct ContactInfo {
  struct { uint8_t pub_key[PUB_KEY_SIZE]{1, 2, 3, 4, 5, 6}; } id;
  int type = ADV_TYPE_REPEATER;
};
struct StrHelper {
  static void strncpy(char* dst, const char* src, size_t n) {
    CHECK(strlen(src) < n);
    strcpy(dst, src);
  }
};

// Combine listener, UI and mesh fixtures; forwarding and all IO stay in memory.
struct MyMesh : Clock {
  ContactInfo peer;
  MyMesh& the_mesh = *this;
  MyMesh *_task = this, *_listener = this, *_serial = this;
  HomePage _page = HomePage::HUB;
  int _sub = SUB_NONE, _reply_return_sub = SUB_NONE, acks = 0;
  struct Prefs { int rx_delay_base = 0; } prefs, *_node_prefs = &prefs;
  struct Radio { float getLastRSSI() { return -84; } } radio_driver;
  ylgr::HubAccess hub_access;
  YlgrPendingRequest pending_phone;
  uint8_t out_frame[128]{}, request_type = 0;
  Frame command;
  std::vector<Frame> phone;
  std::string alert;
  void showAlert(const char* label, int) { alert = label; }
  void notify(UIEventType) { ++acks; }
  void startConnection(const ContactInfo&, uint16_t) { throw std::runtime_error("keepalive"); }
  void writeFrame(const uint8_t* data, int n) { phone.emplace_back(data, data + n); }
  ContactInfo* hubContact() { return &peer; }
  ContactInfo* resolvePeer(const uint8_t* id, size_t n) {
    return n == PUB_KEY_SIZE && !memcmp(id, peer.id.pub_key, n) ? &peer : nullptr;
  }
  auto hubRole(const uint8_t* id) { return hub_access.forPeer(id); }
  int sendRequest(const ContactInfo&, uint8_t type, uint32_t& tag, uint32_t&) {
    request_type = type;
    tag = getCurrentTimeUnique();
    return 1;
  }
  int sendCommandData(const ContactInfo&, uint32_t tag, uint8_t attempt, uint8_t type,
                      const char* text, uint32_t&) {
    CHECK(type == TXT_TYPE_CLI_DATA && attempt == 0);
    command.resize(5 + strlen(text));
    memcpy(command.data(), &tag, 4);
    command[4] = type << 2;
    memcpy(command.data() + 5, text, strlen(text));
    return 1;
  }
  bool onUnhandledResponse(const ContactInfo& from, uint32_t tag, const uint8_t* data, uint8_t len) {
    return handleHubResponse(from, tag, data, len);
  }
  void onContactResponse(const ContactInfo&, const uint8_t*, uint8_t);
  bool sendHubCliCommand(const uint8_t*, const char*);
#include "ui.inc"
  void tick() {
#include "timeout.inc"
  }
  void receive(const Frame& data) { onContactResponse(peer, data.data(), data.size()); }
  void login(hub::MyMesh& server, uint8_t permissions) {
    hub_access.begin(peer.id.pub_key);
    pending_phone.begin(YlgrPendingRequest::Login, peer.id.pub_key, 42, now, 6000);
    server.user.permissions = permissions;
    const int n = server.loginReply(&server.user);
    CHECK(n == 13);
    onContactResponse(peer, server.reply_data, n);
    CHECK(phone.back().size() == 14 && phone.back()[0] == 0x85);
    CHECK(phone.back()[12] == permissions && phone.back()[1] == (permissions == 3));
  }
};
#include "pager_methods.inc"
}  // namespace pager

static void statusFlow() {
  hub::MyMesh server;
  pager::MyMesh ui;
  ui.login(server, 0);
  CHECK(ui.hubRole(ui.peer.id.pub_key) == ylgr::HubAccess::Guest);
  ui.phone.clear();
  ui.walk.begin(ui.now);
  CHECK(ui.sendHubPing() && !ui.sendHubPing());
  const Frame reply = server.status(ui.hub_status.tag, ui.request_type);
  CHECK(reply[0] == 0x79 && reply[3] == 0x12);
  const uint32_t tag = ui.getCurrentTimeUnique();
  ui.pending_phone.begin(YlgrPendingRequest::Status, ui.peer.id.pub_key, tag, ui.now, 6000);
  Frame other = server.status(tag, ui.request_type);
  ui.now += 5999;
  ui.receive(reply);
  CHECK(ui.phone.empty() && !ui.hub_status.pending && ui.hub_has_data && ui.acks == 1);
  CHECK(ui.hub_batt_mv == 3975 && ui.hub_queue_len == 9 && ui.hub_noise == -119);
  CHECK(ui.hub_rssi == -98 && ui.hub_rx_pkts == 0x81234567 && ui.hub_tx_pkts == 0x23456789);
  CHECK(ui.hub_uptime == 76543 && ui.hub_tx_flood == 90123 && ui.hub_tx_direct == 65432);
  CHECK(ui.hub_errors == 0x8123 && ui.hub_snr == -7.25f);
  CHECK(ui.walk.replies == 1 && ui.walk.latest == -84 && ui.hub_rx_time == ui.now);
  CHECK(ui.sendHubPing());
  ui.receive(reply);  // previous UI tag, while both new UI and phone requests are pending
  CHECK(ui.phone.empty() && ui.acks == 1 && ui.hub_status.pending);
  ui.receive(other);
  CHECK(ui.phone.size() == 1 && ui.phone[0].size() == 64 && ui.phone[0][0] == 0x87);
  CHECK(!memcmp(ui.phone[0].data() + 8, other.data() + 4, 56));
  CHECK(ui.hub_status.pending && ui.acks == 1);
  Frame next = server.status(ui.hub_status.tag, ui.request_type);
  ui.receive(Frame(next.begin(), next.begin() + 55));
  CHECK(ui.hub_status.pending && ui.acks == 1 && ui.phone.size() == 2 && ui.phone[1][0] == 0x8c);
  ui.prefs.rx_delay_base = 1;
  ui.receive(next);
  CHECK(ui.acks == 2 && ui.walk.replies == 2 && ui.hub_local_rssi == 0);
  puts("PASS STATUS guest: 60 bytes, 11 UI fields, local RSSI, concurrent phone, stale and short replies");
}

static void timeoutFlow() {
  hub::MyMesh server;
  pager::MyMesh ui;
  ui.walk.begin(ui.now);
  CHECK(ui.sendHubPing());
  Frame late = server.status(ui.hub_status.tag, ui.request_type);
  ui.now += 6000;
  ui.receive(late);
  ui.tick();
  CHECK(!ui.walk.active && !ui.hub_status.pending && ui.hub_timed_out && !ui.hub_has_data);
  CHECK(ui.alert == u8"Нет ответа: стоп");
  ui.receive(late);
  CHECK(ui.acks == 0 && ui.phone.empty());
  CHECK(ui.sendHubPing() && !ui.hub_timed_out);
  ui.receive(server.status(ui.hub_status.tag, ui.request_type));
  CHECK(ui.hub_has_data && ui.acks == 1);
  puts("PASS STATUS at 6000 ms across rollover: late reply ignored, walk stopped, next request accepted");
}

static void cliFlow() {
  hub::MyMesh server;
  pager::MyMesh ui;
  auto send = [&] { ui.sendHubRemoteCmd("get wifi.status", u8"Статус"); };
  ui.login(server, 0);
  send();
  CHECK(ui.command.empty() && !ui.hub_cli.pending && ui.alert == u8"Нет прав");
  ui.login(server, 3);
  send();
  CHECK(ui.hub_cli.pending && ui.command.size() == 23);
  server.user.permissions = 0;
  CHECK(server.receiveCli(ui.command).empty());
  server.user.permissions = 3;
  auto echo = [&] {
    Frame reply = server.receiveCli(ui.command);
    CHECK(reply.size() == 8 + strlen(sample) && reply[4] == 4);
    CHECK(!memcmp(reply.data() + 5, ui.command.data() + 5, 3));
    return std::string(reply.begin() + 5, reply.end());
  };
  const auto text = echo();
  CHECK(server.receiveCli(ui.command).empty());
  CHECK(!ui.handleHubCliReply(ui.peer, sample));
  ui.now += 7999;
  CHECK(ui.handleHubCliReply(ui.peer, text.c_str()));
  CHECK(!strcmp(ui.hub_cli_reply, sample) && ui.acks == 1 && !ui.hub_cli.pending);
  send();
  CHECK(ui.handleHubCliReply(ui.peer, text.c_str()) && ui.hub_cli.pending);
  const auto late = echo();
  ui.now += 8000;
  ui.tick();
  CHECK(!ui.hub_cli.pending && ui.handleHubCliReply(ui.peer, late.c_str()));
  CHECK(!ui.hub_cli_reply[0] && ui.acks == 1);
  send();
  const auto revoked = echo();
  ui.hub_access.revoke(ui.peer.id.pub_key);
  CHECK(ui.handleHubCliReply(ui.peer, revoked.c_str()));
  CHECK(!ui.hub_cli.pending && !ui.hub_cli_reply[0] && ui.acks == 1);
  puts("PASS LOGIN role bytes and CLI: guest gates, admin prefix echo, UTF-8, stale reply, 8000 ms, revocation");
}

int main() {
  try {
    statusFlow();
    timeoutFlow();
    cliFlow();
    puts("LIMIT Local overlay excerpts only. Simulated ACL, clocks, sensors, Wi-Fi text and transport.");
    puts("LIMIT No authentication, device, link, delivery or display validation.");
  } catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
  }
}
