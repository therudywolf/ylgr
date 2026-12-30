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
constexpr int ADV_TYPE_REPEATER = 2, ADV_TYPE_ROOM = 3, MSG_SEND_FAILED = -1, MSG_SEND_SENT_FLOOD = 2;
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
  int loginReply(ClientInfo* client, const uint8_t* data, size_t data_len) {
#include "login.inc"
  }
  Frame response(const Frame& request, uint8_t permissions, bool legacy = false) {
    CHECK(request.size() >= 4);
    user.permissions = permissions;
    const uint8_t* body = request.data() + 4;
    size_t n = request.size() - 4;
    if (legacy) n = strnlen(reinterpret_cast<const char*>(body), n);
    const int used = loginReply(&user, body, n);
    return Frame(reply_data, reply_data + used);
  }
  void dispatchCommand(uint32_t, char* command, char* reply, bool usb) {
    CHECK(!usb);  // A remote frame must never acquire serial-console privileges.
    *reply = 0;
#include "cli_command.inc"
  }
  Frame receiveCli(Frame request) {
    auto* client = &user;
    uint8_t sampleSecret[32]{};
    [[maybe_unused]] const uint8_t* secret = sampleSecret;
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
  uint32_t sync_since = 33;
  uint8_t out_path_len = 0, out_path[64]{};
  uint32_t lastmod = 0;
};

// Model only the copy operation on the one fixed two-byte path used below.
namespace mesh {
struct Packet {
  static bool isValidPathLen(uint8_t n) { return n == 0x41; }
  static int writePath(uint8_t* dst, const uint8_t* src, uint8_t n) {
    CHECK(isValidPathLen(n));
    memcpy(dst, src, 2);
    return 2;
  }
  static uint8_t copyPath(uint8_t* dst, const uint8_t* src, uint8_t n) {
    writePath(dst, src, n);
    return n;
  }
};
}
constexpr uint8_t PAYLOAD_TYPE_RESPONSE = 1, PAYLOAD_TYPE_ACK = 3;
struct BaseChatMesh : Clock {
  int txt_send_timeout = 0;
  int* processAck(uint8_t*) { throw std::runtime_error("unexpected ACK"); }
  void onContactPathUpdated(const ContactInfo&) {}
  virtual void onContactResponse(const ContactInfo&, const uint8_t*, uint8_t) = 0;
  virtual bool onContactPathRecv(ContactInfo&, uint8_t*, uint8_t, uint8_t*, uint8_t,
                                 uint8_t, uint8_t*, uint8_t);
};
#include "base_path.inc"
struct StrHelper {
  static void strncpy(char* dst, const char* src, size_t n) {
    CHECK(strlen(src) < n);
    strcpy(dst, src);
  }
};

// Combine listener, UI and mesh fixtures; forwarding and all IO stay in memory.
struct MyMesh : BaseChatMesh {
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
  void onContactResponse(const ContactInfo&, const uint8_t*, uint8_t) override;
  bool onContactPathRecv(ContactInfo&, uint8_t*, uint8_t, uint8_t*, uint8_t,
                         uint8_t, uint8_t*, uint8_t) override;
  int probes = 0;
  void onProbePath(const ContactInfo&, uint32_t) { ++probes; }
  bool pathReply(Frame data) {
    uint8_t in[2] = {3,4}, out[2] = {5,6};
    return onContactPathRecv(peer, in, 0x41, out, 0x41, PAYLOAD_TYPE_RESPONSE,
                              data.data(), data.size());
  }
  bool sendHubCliCommand(const uint8_t*, const char*);
#include "ui.inc"
  void tick() {
#include "timeout.inc"
  }
  void receive(const Frame& data) { onContactResponse(peer, data.data(), data.size()); }
  Frame sent;
  bool failSend = false;
  int errors = 0;
  void stopConnection(const uint8_t*) {}
  void writeOKFrame() {}
  void writeErrFrame(int) { ++errors; }
  ContactInfo* lookupContactByPubKey(const uint8_t* key, size_t n) { return resolvePeer(key, n); }
  int sendLogin(const ContactInfo& recipient, const char* password, uint32_t& timeout, const uint32_t* attempt) {
#include "login_payload.inc"
    if (failSend) return MSG_SEND_FAILED;
    sent.assign(temp, temp + tlen);
    timeout = 6000;
    return MSG_SEND_SENT_FLOOD;
  }
  void appCommand(uint8_t command, const std::string& value = "") {
    uint8_t cmd_frame[64]{};
    cmd_frame[0] = command;
    memcpy(cmd_frame + 1, peer.id.pub_key, PUB_KEY_SIZE);
    const size_t len = 1 + PUB_KEY_SIZE + value.size();
    CHECK(len < sizeof(cmd_frame));
    memcpy(cmd_frame + 1 + PUB_KEY_SIZE, value.c_str(), value.size());
    if (false) {
#include "app_login.inc"
    }
  }
  Frame requestLogin(const std::string& value = "") {
    const size_t frames = phone.size();
    appCommand(CMD_SEND_LOGIN, value);
    CHECK(phone.size() == frames + 1 && phone.back().size() == 10 && phone.back()[0] == RESP_CODE_SENT);
    phone.pop_back();
    return sent;
  }
  void login(hub::MyMesh& server, uint8_t permissions) {
    auto answer = server.response(requestLogin(), permissions);
    CHECK(answer.size() == 16);
    receive(answer);
    CHECK(!phone.empty());
    CHECK(phone.back().size() == 14 && phone.back()[0] == 0x85);
    CHECK(phone.back()[12] == permissions && phone.back()[1] == (permissions == 3));
  }
};
#include "pager_methods.inc"
}  // namespace pager

static void loginFlow() {
  hub::MyMesh server;
  for (int pad = 0; pad <= 15; ++pad) {
    pager::MyMesh ui;
    const Frame first = ui.requestLogin(std::string(16, 'x'));
    CHECK(first.size() == 27 && first[19] == 0);
    Frame admin = server.response(first, 3);
    const Frame next = ui.requestLogin();
    CHECK(next.size() == 12 && next[4] == 0);
    Frame guest = server.response(next, 0);
    CHECK(admin.size() == 16 && guest.size() == 16);
    CHECK(memcmp(admin.data() + 8, guest.data() + 8, 4));
    admin.resize(16 + pad);
    guest.resize(16 + pad);
    ui.receive(admin);
    CHECK(ui.phone.empty() && !ui.hubAdmin());
    ui.receive(guest);
    CHECK(ui.phone.size() == 1 && ui.phone.back().size() == 14);
    CHECK(!memcmp(ui.phone.back().data() + 8, guest.data(), 4));
    CHECK(ui.phone.back()[1] == 0 && ui.phone.back()[12] == 0);
    CHECK(ui.hubRole(ui.peer.id.pub_key) == ylgr::HubAccess::Guest);
    ui.receive(admin);
    ui.receive(guest);
    CHECK(ui.phone.size() == 1 && !ui.hubAdmin());
  }
  pager::MyMesh ui;
  Frame late = server.response(ui.requestLogin(), 3);
  ui.appCommand(CMD_LOGOUT);
  ui.receive(late);
  CHECK(ui.phone.empty() && !ui.hubAdmin());
  late = server.response(ui.requestLogin(), 3);
  ui.failSend = true;
  ui.appCommand(CMD_SEND_LOGIN);
  ui.receive(late);
  CHECK(ui.errors == 1 && ui.phone.empty() && !ui.hubAdmin());
  ui.failSend = false;
  late = server.response(ui.requestLogin(), 3);
  ui.now += 6000;
  ui.receive(late);
  CHECK(ui.phone.empty() && !ui.hubAdmin());
  ui.login(server, 3);
  CHECK(ui.hubAdmin());
  puts("PASS shared LOGIN wire: stale admin before guest, padding 0..15, logout, failed retry, timeout and fresh admin");
}

static void mixedVersions() {
  hub::MyMesh server;
  pager::MyMesh ui;
  Frame legacy(16, 0);
  CHECK(server.response(legacy, 0).size() == 13);
  legacy[4] = 'x';
  CHECK(server.response(legacy, 3).size() == 13);
  const auto current = ui.requestLogin("x");
  auto classic = server.response(current, 3, true);
  CHECK(classic.size() == 13);
  ui.receive(classic);
  CHECK(ui.hubAdmin());
  ui.phone.clear();
  const auto old = server.response(ui.requestLogin(), 3, true);
  const auto retry = ui.requestLogin();
  ui.receive(old);
  CHECK(!ui.hubAdmin() && ui.phone.empty());
  ui.receive(server.response(retry, 0));
  CHECK(ui.phone.size() == 1 && !ui.hubAdmin());
  ui.peer.type = ADV_TYPE_ROOM;
  const auto room = ui.requestLogin("x");
  CHECK(room.size() == 9 && room[4] == 33 && room[8] == 'x');
  puts("PASS mixed versions: unmarked 13-byte reply, single legacy login, ambiguous retry rejected, ROOM unchanged");
}

static void loginInPath() {
  hub::MyMesh server;
  pager::MyMesh ui;
  auto stale = server.response(ui.requestLogin(), 3);
  auto latest = server.response(ui.requestLogin(), 0);
  stale.resize(28);
  latest.resize(28);
  CHECK(ui.pathReply(stale));
  CHECK(ui.phone.empty() && !ui.hubAdmin() && ui.probes == 0);
  CHECK(ui.pathReply(latest));
  CHECK(ui.phone.size() == 1 && ui.phone.back().front() == PUSH_CODE_LOGIN_SUCCESS);
  CHECK(ui.hubRole(ui.peer.id.pub_key) == ylgr::HubAccess::Guest && ui.probes == 0);
  CHECK(ui.peer.out_path_len == 0x41 && ui.peer.out_path[1] == 6);
  uint32_t collision;
  memcpy(&collision, stale.data(), 4);
  ui.pending_phone.begin(YlgrPendingRequest::Discovery, ui.peer.id.pub_key, collision, ui.now, 6000);
  CHECK(ui.pathReply(stale));
  CHECK(ui.phone.size() == 1 && ui.probes == 0);
  auto real = server.status(collision, REQ_TYPE_GET_STATUS);
  CHECK(!ui.pathReply(real));
  CHECK(ui.phone.size() == 2 && ui.phone.back().front() == PUSH_CODE_PATH_DISCOVERY_RESPONSE);
  puts("PASS wrapped PATH login, actual dispatch, stale role and discovery tag collision");
}

static void statusFlow() {
  hub::MyMesh server;
  pager::MyMesh ui;
  ui.login(server, 0);
  CHECK(ui.hubRole(ui.peer.id.pub_key) == ylgr::HubAccess::Guest);
  ui.phone.clear();
  ui.walk.begin(ui.now);
  CHECK(ui.sendHubPing() && !ui.sendHubPing());
  const Frame reply = server.status(ui.hub_status.tag, ui.request_type);
  CHECK(ui.hub_status.tag == 0x1234567a); // login and status each consume one RTC tick
  CHECK(!memcmp(reply.data(), &ui.hub_status.tag, sizeof(ui.hub_status.tag)));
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

static void changedPinFlow() {
  hub::MyMesh server;
  pager::MyMesh ui;
  const auto a = ui.peer;
  auto b = a, other = a;
  ++b.id.pub_key[PUB_KEY_SIZE - 1];
  other.id.pub_key[PUB_KEY_SIZE - 1] += 2;
  const auto started = ui.now;
  CHECK(ui.sendHubPing());
  const auto tagA = ui.hub_status.tag;
  const Frame replyA = server.status(tagA, ui.request_type);
  ui.hub_status.pending = false;  // stop or select a different pin
  ui.peer = b;
  ++ui.now;
  CHECK(ui.sendHubPing());
  const auto tagB = ui.hub_status.tag;
  const Frame replyB = server.status(tagB, ui.request_type);
  ui.now += 2000;  // rollover between request and response
  ui.onContactResponse(a, replyA.data(), replyA.size());
  CHECK(ui.phone.empty() && ui.hub_status.pending && !ui.hub_has_data && ui.acks == 0);
  ui.onContactResponse(other, replyA.data(), replyA.size());
  CHECK(ui.phone.size() == 1 && ui.phone.back()[0] == PUSH_CODE_BINARY_RESPONSE);
  ui.hub_status.pending = false;
  ui.peer = a;
  CHECK(ui.sendHubPing());
  ui.onContactResponse(b, replyB.data(), replyB.size());
  ui.receive(replyA);
  CHECK(ui.phone.size() == 1 && ui.hub_status.pending && ui.acks == 0);
  ui.receive(server.status(ui.hub_status.tag, ui.request_type));
  CHECK(ui.hub_has_data && !ui.hub_status.pending && ui.acks == 1);
  CHECK(ui.hub_status.owns(a.id.pub_key, tagA, started + 59999U));
  CHECK(!ui.hub_status.owns(a.id.pub_key, tagA, started + 60000U));

  const uint16_t token = ylgr::cliToken(7);
  const char result[] = {char(token >> 8), char(token), '|', 'O', 'K', 0};
  ui.hub_cli.start(a.id.pub_key, token, started);
  ui.hub_cli.pending = false;
  ui.hub_cli.start(b.id.pub_key, token, ui.now);
  CHECK(ui.handleHubCliReply(a, result) && ui.hub_cli.pending);
  CHECK(!ui.handleHubCliReply(other, result) && ui.hub_cli.pending);
  CHECK(ui.handleHubCliReply(b, result) && !ui.hub_cli.pending);
  CHECK(!ui.hub_cli_reply[0]);  // no current administrator role
  puts("PASS STATUS and CLI after pin changes: A-B-A, same prefix, unrelated phone reply, tag reuse, wrap and expiry");
}

static void walkFlow() {
  hub::MyMesh server;
  pager::MyMesh ui;
  const uint32_t started = ui.now;
  ui.walk.begin(started);
  CHECK(ui.sendHubPing());
  for (unsigned n = 1; n <= 120; ++n) {
    CHECK(ui.hub_status.pending && ui.walk.sent == n);
    ui.receive(server.status(ui.hub_status.tag, ui.request_type));
    CHECK(!ui.hub_status.pending && ui.walk.replies == n);
    ui.now = started + 15000U * n - 1;
    ui.tick();
    CHECK(ui.walk.active && !ui.hub_status.pending && ui.walk.sent == n);
    ++ui.now;
    ui.tick();
  }
  CHECK(!ui.walk.active && !ui.hub_status.pending && ui.walk.sent == 120);
  CHECK(ui.alert == u8"Автостоп: 30 мин");
  ui.now += 15000;
  ui.tick();
  CHECK(!ui.hub_status.pending && ui.walk.sent == 120);
  puts("PASS virtual coverage walk: 120 exchanges at 15 s, automatic stop at 30 min across wrap");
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
    changedPinFlow();
    walkFlow();
    timeoutFlow();
    cliFlow();
    loginFlow();
    mixedVersions();
    loginInPath();
    puts("LIMIT Local firmware excerpts only. Simulated ACL, clocks, sensors, Wi-Fi text and transport.");
    puts("LIMIT No authentication, device, link, delivery or display validation.");
  } catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
  }
}
