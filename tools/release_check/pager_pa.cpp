// Offline dispatcher regression. The radio records a PA decision at each TX attempt.
#include <helpers/StaticPoolPacketManager.h>
#include <helpers/YlgrPa.h>
#include <helpers/YlgrPower.h>
#include "YlgrSos.h"
#include "YlgrSettings.h"
#include "../repeater_bench/stubs/PrefsFS.h"
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#define CHECK(test) do { if (!(test)) { \
  std::fprintf(stderr, "FAIL pager_pa:%d: %s\n", __LINE__, #test); std::exit(1); \
} } while (false)

namespace {
using ylgr::PaMode;
constexpr uint8_t header = (PAYLOAD_TYPE_RAW_CUSTOM << PH_TYPE_SHIFT) | ROUTE_TYPE_DIRECT;
constexpr uint8_t eco = static_cast<uint8_t>(PaMode::Eco);
constexpr uint8_t normal = static_cast<uint8_t>(PaMode::Normal);
constexpr uint8_t turbo = static_cast<uint8_t>(PaMode::Turbo);
static_assert(eco == 0 && turbo == 1 && normal == 2, "Preserve stored mode values");

struct Clock : mesh::MillisecondClock {
  unsigned long now = 0;
  unsigned long getMillis() override { return now; }
};

struct Radio : mesh::Radio {
  bool busy = false, reject = false, complete = true, sending = false;
  bool prepared = false, pa = false;
  int attempts = 0;
  uint8_t id = 0;
  int recvRaw(uint8_t*, int) override { return 0; }
  uint32_t getEstAirtimeFor(int) override { return 20; }
  float packetScore(float, int) override { return 0.85f; }
  bool isReceiving() override { return busy; }
  bool isInRecvMode() const override { return !sending; }
  bool startSendRaw(const uint8_t* bytes, int len) override {
    CHECK(prepared && !sending);
    prepared = false;
    CHECK(len == 3 && bytes[0] == header && bytes[1] == 0);
    id = bytes[2];
    ++attempts;
    sending = !reject;
    return sending;
  }
  bool isSendComplete() override { return complete; }
  void onSendFinished() override { CHECK(sending); sending = false; }
};

// Firmware pools live for the process. One slot forces immediate reuse after a failure.
StaticPoolPacketManager pairPool(2), singlePool(1);

struct Pager : mesh::Dispatcher {
  Radio& radio;
  uint8_t mode = normal;
  bool sos = false;
  int failures = 0;
  Pager(Radio& link, Clock& clock, StaticPoolPacketManager& pool)
      : Dispatcher(link, clock, pool), radio(link) { begin(); }
  mesh::DispatcherAction onRecvPacket(mesh::Packet*) override { return ACTION_RELEASE; }
  void logTxFail(mesh::Packet*, int) override { ++failures; }
  void prepareTx(const mesh::Packet& packet) override {
    CHECK(!radio.prepared && !radio.sending);
    radio.prepared = true;
    radio.pa = ylgr::paEnabled(mode, packet.tx_boost, sos);
  }
  void queue(uint8_t id, bool boost, uint8_t priority = 0, uint32_t delay = 0) {
    auto* packet = obtainNewPacket();
    CHECK(packet && !packet->tx_boost);
    packet->header = header;
    packet->payload_len = 1;
    packet->payload[0] = id;
    if (boost) packet->tx_boost = true;
    sendPacket(packet, priority, delay);
  }
};

void modesAndWire() {
  CHECK(ylgr::nextPa(eco) == normal && ylgr::nextPa(normal) == turbo && ylgr::nextPa(turbo) == eco);
  for (auto mode : {eco, normal, turbo}) {
    CHECK(ylgr::normalizedPa(mode) == mode);
    const char* pref = ylgr::paPreference(ylgr::paLabel(mode));
    CHECK(pref && pref[0] == '0' + mode && pref[1] == '\0');
  }
  CHECK(ylgr::normalizedPa(255) == eco && !ylgr::paEnabled(255, true, false));
  const char* off = ylgr::paPreference("off");
  const char* on = ylgr::paPreference("on");
  CHECK(off && !std::strcmp(off, "0"));
  CHECK(on && !std::strcmp(on, "1"));
  CHECK(!ylgr::paPreference("normalx"));
  for (bool boost : {false, true}) {
    CHECK(!ylgr::paEnabled(eco, boost, false));
    CHECK(ylgr::paEnabled(normal, boost, false) == boost);
    CHECK(ylgr::paEnabled(turbo, boost, false));
    for (auto mode : {eco, normal, turbo}) CHECK(ylgr::paEnabled(mode, boost, true));

    const uint8_t frame[] = {header, 0x41, 0x12, 0x34, 0xaa};
    uint8_t out[MAX_TRANS_UNIT]{};
    mesh::Packet packet;
    CHECK(packet.readFrom(frame, sizeof(frame)));
    packet.tx_boost = boost;
    CHECK(packet.getRawLength() == sizeof(frame));
    CHECK(packet.writeTo(out) == sizeof(frame));
    CHECK(std::memcmp(out, frame, sizeof(frame)) == 0);
    CHECK(packet.readFrom(out, sizeof(frame)) && !packet.tx_boost);
  }
  std::puts("PASS pager PA modes, SOS override and unchanged wire bytes");
}

void persistedModes() {
  using namespace ylgr::settings;
  auto write = [](PrefsFS& fs, const std::string& data) {
    return replace(fs, reinterpret_cast<const uint8_t*>(data.data()), data.size());
  };
  const std::string previous = "{radio:{fem_txgain:1}}";
  const std::string next = "{radio:{fem_txgain:2},padding:" + std::string(135, '0') + "}";
  for (auto fault : {PrefsFS::NoSpace, PrefsFS::ShortWrite, PrefsFS::ShortRead, PrefsFS::BadWrite}) {
    PrefsFS fs;
    CHECK(write(fs, previous));
    fs.fault = fault;
    CHECK(!write(fs, next));
    fs.fault = PrefsFS::None;
    CHECK(fs.files.at(recover(fs)) == previous);
    CHECK(write(fs, next));
    CHECK(fs.files.at(recover(fs)) == next);
  }
  for (int step = 1; step <= 3; ++step) {
    PrefsFS fs;
    CHECK(write(fs, previous));
    fs.cutAfter = step;
    try {
      write(fs, next);
      CHECK(false);
    } catch (const PrefsFS::PowerCut&) {}
    PrefsFS reboot;
    reboot.files = fs.files;
    const auto* path = recover(reboot);
    CHECK(reboot.files.at(path) == (step < 3 ? previous : next));
    CHECK(write(reboot, previous));
    CHECK(reboot.files.at(recover(reboot)) == previous);
  }
  std::puts("PASS pager settings survive read, write and interrupted replacement failures");
}

void overridesAndLimits() {
  int8_t drive = 10;
  CHECK(YlgrPower::parse("-9", drive) && drive == -9);
  CHECK(YlgrPower::parse("+22", drive) && drive == 22);
  for (const char* invalid : {"-10", "23", "7x", "", "twelve", "99999999999"}) {
    CHECK(!YlgrPower::parse(invalid, drive) && drive == 22);
  }
  const uint32_t start = UINT32_MAX - 1000;
  for (uint8_t mode : {eco, normal, turbo}) {
    YlgrSos session;
    CHECK(session.prepare());
    CHECK(!session.begin(start, false, mode == turbo));
    CHECK(!session.boostActive(start));
    CHECK(session.prepare());
    session.begin(start, true, mode == turbo);
    CHECK(ylgr::paEnabled(mode, false, session.boostActive(start)));
    CHECK(session.boostActive(start + YlgrSos::TurboMs - 1));
    CHECK(!session.boostActive(start + YlgrSos::TurboMs));
    session.restoreEco(start + YlgrSos::TurboMs, true, mode == turbo);
    CHECK(ylgr::paEnabled(mode, false, session.boostActive(start)) == (mode == turbo));
    CHECK(ylgr::paEnabled(mode, true, false) == (mode != eco));
  }
  std::puts("PASS pager signed drive validation, real SOS deadline and PA restoration");
}

void priorityAndCad() {
  Clock clock;
  Radio radio;
  Pager pager(radio, clock, pairPool);
  pager.queue(1, true, 2);
  radio.busy = true;
  clock.now = 1;
  pager.loop();
  CHECK(!radio.prepared && radio.attempts == 0);
  pager.queue(2, false, 0);
  radio.busy = false;
  clock.now += 201;  // CAD retry delay is 200 ms
  pager.loop();
  CHECK(radio.attempts == 1 && radio.id == 2 && !radio.pa);
  ++clock.now;
  pager.loop();
  ++clock.now;
  pager.loop();
  CHECK(radio.attempts == 2 && radio.id == 1 && radio.pa);
  ++clock.now;
  pager.loop();
  CHECK(pager.getNumSentDirect() == 2 && pairPool.getFreeCount() == 2);
  std::puts("PASS pager PA follows the selected packet after CAD and priority reordering");
}

void delayedModeChange() {
  Clock clock;
  clock.now = UINT32_MAX - 5UL;  // PacketQueue schedules on a 32-bit clock even on LP64
  Radio radio;
  Pager pager(radio, clock, singlePool);
  pager.mode = eco;
  pager.queue(3, false, 0, 10);
  clock.now += 9;
  pager.loop();
  CHECK(!radio.prepared && radio.attempts == 0);
  pager.sos = true;
  ++clock.now;
  pager.loop();
  CHECK(radio.attempts == 1 && radio.id == 3 && radio.pa);
  ++clock.now;
  pager.loop();
  pager.sos = false;
  pager.queue(4, true);
  ++clock.now;
  pager.loop();
  CHECK(radio.attempts == 2 && radio.id == 4 && !radio.pa);
  ++clock.now;
  pager.loop();
  CHECK(singlePool.getFreeCount() == 1 && pager.getNumSentDirect() == 2);
  std::puts("PASS pager SOS sampled at TX, ECO restored, queue clock rollover");
}

void failureAndReuse(bool timeout) {
  Clock clock;
  clock.now = ULONG_MAX - 15;  // Dispatcher expiry uses native unsigned long
  Radio radio;
  Pager pager(radio, clock, singlePool);
  radio.reject = !timeout;
  radio.complete = false;
  pager.queue(5, true);
  ++clock.now;
  pager.loop();
  CHECK(radio.attempts == 1 && radio.id == 5 && radio.pa);
  if (timeout) {
    clock.now += 29;  // 20 ms estimate with a 1.5x timeout
    pager.loop();
    CHECK(radio.sending && !pager.failures && singlePool.getFreeCount() == 0);
    clock.now += 2;
    pager.loop();
  }
  CHECK(!radio.sending && pager.failures == 1 && pager.getNumSentDirect() == 0);
  CHECK(singlePool.getFreeCount() == 1 && singlePool.getOutboundTotal() == 0);
  // RX uses allocNew directly, bypassing Dispatcher::obtainNewPacket.
  auto* reused = singlePool.allocNew();
  CHECK(reused && !reused->tx_boost);
  singlePool.free(reused);
  radio.reject = false;
  radio.complete = true;
  pager.queue(6, false);
  ++clock.now;
  pager.loop();
  CHECK(radio.attempts == 2 && radio.id == 6 && !radio.pa && radio.sending);
  ++clock.now;
  pager.loop();
  CHECK(singlePool.getFreeCount() == 1 && pager.getNumSentDirect() == 1 && pager.failures == 1);
  std::puts(timeout ? "PASS pager TX timeout across rollover and clean slot reuse"
                    : "PASS pager TX start failure and clean slot reuse");
}
}  // namespace

int main() {
  modesAndWire();
  persistedModes();
  overridesAndLimits();
  priorityAndCad();
  delayedModeChange();
  failureAndReuse(false);
  failureAndReuse(true);
  std::puts("LIMIT synthetic radio and SOS state, no physical PA measurement");
}
