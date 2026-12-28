#include "bench.h"
#include <helpers/StaticPoolPacketManager.h>
#include <cstring>
#include "YlgrRepeater.h"

namespace {
using Bytes = std::vector<uint8_t>;

struct Clock : mesh::MillisecondClock {
  unsigned long now = 0;
  unsigned long getMillis() override { return now; }
};

struct Link : mesh::Radio {
  Bytes in, out;
  bool sending = false, complete = true;
  int sends = 0;
  bool interrupt = false;
  int attempts = 0;
  int power = 21, txPower = 0;
  int recvRaw(uint8_t* bytes, int capacity) override {
    const int len = static_cast<int>(in.size());
    if (len && len <= capacity) std::memcpy(bytes, in.data(), len);
    in.clear();
    return len;
  }
  uint32_t getEstAirtimeFor(int) override { return 20; }
  float packetScore(float, int) override { return 0.85f; }
  bool startSendRaw(const uint8_t* bytes, int len) override {
    CHECK(!sending);
    ++attempts;
    if (interrupt) return false;
    txPower = power;
    out.assign(bytes, bytes + len);
    ++sends;
    sending = true;
    return true;
  }
  bool isSendComplete() override { return complete; }
  bool sendWasDeferred() const override { return interrupt; }
  void onSendFinished() override { sending = false; }
  bool isInRecvMode() const override { return !sending; }
};

// Keep the firmware's fixed pool alive for the process. One slot makes leaks visible.
StaticPoolPacketManager pool(1);
struct Relay : mesh::Dispatcher {
  ylgr::RadioTasks maintenance;
  bool settingsPending() const override { return maintenance.settingsPending(_ms->getMillis()); }
  int rawLen = 0, rxLen = 0, txLen = 0, failLen = 0;
  Relay(Link& link, Clock& clock) : Dispatcher(link, clock, pool) { begin(); }
  // Isolate dispatcher framing and queueing from routing policy and payload handling.
  mesh::DispatcherAction onRecvPacket(mesh::Packet*) override { return ACTION_RETRANSMIT(0); }
  void logRxRaw(float, float, const uint8_t*, int len) override { rawLen = len; }
  void logRx(mesh::Packet*, int len, float) override { rxLen = len; }
  int completed = 0;
  uint32_t elapsedTx = 0;
  void logTx(mesh::Packet*, int len) override {
    txLen = len;
    elapsedTx = lastTxDurationMs();
    ++completed;
  }
  void logTxFail(mesh::Packet*, int len) override { failLen = len; }
};

constexpr uint8_t routes[] = {ROUTE_TYPE_DIRECT, ROUTE_TYPE_FLOOD,
                              ROUTE_TYPE_TRANSPORT_DIRECT, ROUTE_TYPE_TRANSPORT_FLOOD};

Bytes frame(uint8_t route, uint8_t path, int pathBytes, const Bytes& payload) {
  Bytes raw{static_cast<uint8_t>((PAYLOAD_TYPE_RAW_CUSTOM << PH_TYPE_SHIFT) | route)};
  if (route == ROUTE_TYPE_TRANSPORT_DIRECT || route == ROUTE_TYPE_TRANSPORT_FLOOD) {
    raw.insert(raw.end(), {0x12, 0x34, 0x56, 0x78});
  }
  raw.push_back(path);
  for (int i = 0; i < pathBytes; ++i) raw.push_back(static_cast<uint8_t>(i + 1));
  raw.insert(raw.end(), payload.begin(), payload.end());
  return raw;
}

Bytes encode(const mesh::Packet& pkt) {
  Bytes bytes(MAX_TRANS_UNIT);
  bytes.resize(pkt.writeTo(bytes.data()));
  return bytes;
}

TEST(relay_mow_utf8_round_trip) {
  const std::string text = u8"Проверка связи, Ёж!";
  const Bytes payload(text.begin(), text.end());
  for (uint8_t route : routes) {
    Clock clock;
    Link link;
    Relay relay(link, clock);
    const Bytes raw = frame(route, 0x42, 4, payload);
    link.in = raw;
    ++clock.now;
    relay.loop();
    CHECK(link.sending && link.sends == 1 && link.out == raw);
    CHECK(relay.rxLen == static_cast<int>(raw.size()));
    ++clock.now;
    relay.loop();
    CHECK(relay.txLen == relay.rxLen && relay.failLen == 0);
    CHECK(!link.sending && pool.getFreeCount() == 1);
    mesh::Packet pkt;
    CHECK(pkt.readFrom(link.out.data(), link.out.size()));
    CHECK(pkt.getRouteType() == route && pkt.getPathHashCount() == 2 && pkt.getPathHashSize() == 2);
    CHECK(pkt.payload_len == payload.size() && std::memcmp(pkt.payload, payload.data(), payload.size()) == 0);
    CHECK(encode(pkt) == raw);
    CHECK(relay.getNumRecvDirect() == pkt.isRouteDirect() && relay.getNumSentDirect() == pkt.isRouteDirect());
    CHECK(relay.getNumRecvFlood() == pkt.isRouteFlood() && relay.getNumSentFlood() == pkt.isRouteFlood());
  }
}

TEST(relay_rejects_all_truncated_prefixes_without_mutation) {
  Clock clock;
  Link link;
  Relay relay(link, clock);
  mesh::Packet pkt;
  const Bytes before = frame(ROUTE_TYPE_TRANSPORT_DIRECT, 1, 1, {0xaa, 0xbb});
  CHECK(pkt.readFrom(before.data(), before.size()));
  for (uint8_t route : routes) {
    const Bytes raw = frame(route, 0x42, 4, {0xff});
    for (size_t len = 0; len < raw.size(); ++len) {
      // Separate allocation so a sanitizer can catch reads beyond the prefix.
      const Bytes prefix(raw.begin(), raw.begin() + len);
      CHECK(!pkt.readFrom(prefix.data(), len));
      CHECK(encode(pkt) == before);
      CHECK(!relay.tryParsePacket(&pkt, prefix.data(), len));
      CHECK(encode(pkt) == before);
      link.in = prefix;
      ++clock.now;
      relay.loop();
      CHECK(link.sends == 0 && relay.rxLen == 0 && pool.getFreeCount() == 1);
    }
  }
  CHECK(relay.getNumRecvDirect() == 0 && relay.getNumRecvFlood() == 0);
  CHECK(relay.getReceiveAirTime() == 0);
}

TEST(relay_path_and_payload_limits) {
  Clock clock;
  Link link;
  Relay relay(link, clock);
  mesh::Packet pkt;
  for (uint8_t route : routes) {
    for (int code = 0; code <= 255; ++code) {
      const int width = 1 + code / 64;
      const int bytes = width * (code % 64);
      const bool valid = width <= 3 && bytes <= MAX_PATH_SIZE;
      const Bytes raw = frame(route, code, bytes, {0x00});
      if (raw.size() <= MAX_TRANS_UNIT) CHECK(pkt.readFrom(raw.data(), raw.size()) == valid);
      CHECK(relay.tryParsePacket(&pkt, raw.data(), raw.size()) == valid);
      if (valid) CHECK(encode(pkt) == raw);
    }
    Bytes full = frame(route, 0x60, MAX_PATH_SIZE, Bytes(MAX_PACKET_PAYLOAD, 0xa5));
    CHECK(relay.tryParsePacket(&pkt, full.data(), full.size()));
    CHECK(pkt.getPathByteLen() == MAX_PATH_SIZE && pkt.payload_len == MAX_PACKET_PAYLOAD);
    CHECK(encode(pkt) == full);
    full.push_back(0);
    CHECK(!pkt.readFrom(full.data(), full.size()));
    CHECK(!relay.tryParsePacket(&pkt, full.data(), full.size()));
  }
}

TEST(relay_invalid_lengths_versions_and_transport_reuse) {
  Clock clock;
  Link link;
  Relay relay(link, clock);
  mesh::Packet pkt;
  Bytes raw = frame(ROUTE_TYPE_DIRECT, 0, 0, {0x01});
  CHECK(!pkt.readFrom(nullptr, 3));
  CHECK(!relay.tryParsePacket(nullptr, raw.data(), 3));
  CHECK(!relay.tryParsePacket(&pkt, nullptr, 3));
  CHECK(!relay.tryParsePacket(&pkt, raw.data(), -253));
  CHECK(!relay.tryParsePacket(&pkt, raw.data(), 259));
  link.in.resize(MAX_TRANS_UNIT + 1);
  ++clock.now;
  relay.loop();
  CHECK(relay.rawLen == 0 && link.sends == 0);
  pkt.transport_codes[0] = pkt.transport_codes[1] = 0xffff;
  CHECK(relay.tryParsePacket(&pkt, raw.data(), raw.size()));
  CHECK(!pkt.transport_codes[0] && !pkt.transport_codes[1]);
  raw[0] |= PAYLOAD_VER_2 << PH_VER_SHIFT;
  CHECK(!pkt.readFrom(raw.data(), raw.size()));
  CHECK(!relay.tryParsePacket(&pkt, raw.data(), raw.size()));
}

TEST(relay_transport_timeout_releases_packet) {
  Clock clock;
  Link link;
  Relay relay(link, clock);
  link.complete = false;
  link.in = frame(ROUTE_TYPE_TRANSPORT_FLOOD, 0x40, 0, {0x55});
  ++clock.now;
  relay.loop();
  CHECK(link.sending && pool.getFreeCount() == 0);
  clock.now += 31;  // 20 ms estimate with 1.5x timeout
  relay.loop();
  CHECK(!link.sending && pool.getFreeCount() == 1);
  CHECK(relay.failLen == static_cast<int>(link.out.size()) && relay.txLen == 0);
  CHECK(relay.completed == 0);
  CHECK(relay.getNumSentFlood() == 0);
}

TEST(relay_late_interrupt_requeues_the_same_frame_once) {
  Clock clock;
  Link link;
  Relay relay(link, clock);
  link.interrupt = true;
  const Bytes raw = frame(ROUTE_TYPE_FLOOD, 0x40, 0, {0x61});
  link.in = raw;
  ++clock.now;
  relay.loop();
  CHECK(link.attempts == 1 && link.sends == 0 && pool.getOutboundTotal() == 1);
  CHECK(relay.failLen == 0);
  link.interrupt = false;
  clock.now += 199;
  relay.loop();
  CHECK(link.sends == 0);
  clock.now += 2;
  relay.loop();
  CHECK(link.sends == 1 && link.out == raw);
  ++clock.now;
  relay.loop();
  CHECK(pool.getFreeCount() == 1 && relay.getNumSentFlood() == 1);
  CHECK(relay.completed == 1 && relay.elapsedTx == 1);
}

TEST(relay_waits_for_confirmed_power_and_logs_only_actual_airtime) {
  Clock clock;
  Link link;
  Relay relay(link, clock);
  link.in = frame(ROUTE_TYPE_FLOOD, 0x40, 0, {0x61});
  relay.maintenance.power.record(21, -1, 0);
  ++clock.now;
  relay.loop();
  CHECK(link.attempts == 0 && pool.getOutboundTotal() == 1);
  clock.now = 5000;
  relay.loop();
  CHECK(link.attempts == 0 && relay.completed == 0);
  relay.maintenance.power.record(21, 0, clock.now);
  ++clock.now;
  relay.loop();
  CHECK(link.sending && link.attempts == 1 && relay.completed == 0);
  clock.now += 16;
  relay.loop();
  CHECK(relay.completed == 1 && relay.elapsedTx == 16);
  CHECK(pool.getFreeCount() == 1);
}

TEST(relay_persistent_power_error_keeps_receiving) {
  Clock clock;
  Link link;
  Relay relay(link, clock);
  relay.maintenance.power.record(21, -1, 0);
  for (int i = 0; i < 40; ++i) {
    ++clock.now;
    relay.maintenance.power.protectRx(pool, clock.now);
    CHECK(pool.getFreeCount() == 1);
    link.in = frame(ROUTE_TYPE_FLOOD, 0x40, 0, {static_cast<uint8_t>(i)});
    relay.loop();
    CHECK(pool.getOutboundTotal() == 1 && link.attempts == 0);
  }
  relay.maintenance.power.protectRx(pool, clock.now);
  CHECK(relay.maintenance.power.dropped == 40 && pool.getFreeCount() == 1);
}

TEST(relay_power_change_precedes_queued_transmit) {
  Clock clock;
  Link link;
  Relay relay(link, clock);
  link.in = frame(ROUTE_TYPE_FLOOD, 0x40, 0, {0x62});
  relay.maintenance.configPending = true;
  ++clock.now;
  relay.loop();
  CHECK(link.attempts == 0 && pool.getOutboundTotal() == 1);
  CHECK(relay.maintenance.poll(link, clock.now, 1, false, true, false) == ylgr::RadioTasks::Reset);
  link.power = 0;
  relay.maintenance.configPending = false;
  ++clock.now;
  relay.loop();
  CHECK(link.sends == 1 && link.txPower == 0);
  ++clock.now;
  relay.loop();
  CHECK(pool.getFreeCount() == 1);
}
}  // namespace
