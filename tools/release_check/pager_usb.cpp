// Host-only regression against the pager's USB diagnostic helper.
#include "YlgrUsbReady.h"
#include <cstdio>
#include <cstdlib>
#include <string>

#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "FAIL pager_usb:%d: %s\n", __LINE__, #expr); std::exit(1); \
} } while (false)

namespace {
struct Board {
  bool usb = true;
  bool isExternalPowered() const { return usb; }
};

// No reads, command parser, blocking flush or radio API.
struct Cdc {
  bool connected = true;
  int probes = 0, writes = 0, space = 256;
  std::string line;
  explicit operator bool() { ++probes; return connected; }
  int availableForWrite() const { return space; }
  size_t write(const uint8_t* data, size_t count) {
    CHECK(connected && space >= (int)count);
    ++writes;
    line.assign((const char*)data, count);
    return count;
  }
};

struct Fixture {
  ylgr::UsbReady report;
  Board board;
  Cdc port;
  ylgr::UsbStatus status{"Ylgr test", true, false, 2, -9, -1};
  int snapshots = 0;
  void tick(uint32_t now) {
    report.tick(now, board, port, [this] { ++snapshots; return status; });
  }
};

void boot() {
  Fixture f;
  f.tick(0);
  f.tick(5999);
  CHECK(!f.port.probes && !f.snapshots);
  f.tick(6000);
  CHECK(f.port.line == "YLGR_READY Ylgr test up=6 oled=1 ble=0 pa=2 sx=-9 power_rc=-1\n");
  f.tick(29999);
  CHECK(f.port.writes == 1);
  f.status.ble = true;
  f.tick(30000);
  CHECK(f.port.line == "YLGR_READY Ylgr test up=30 oled=1 ble=1 pa=2 sx=-9 power_rc=-1\n");
  f.tick(59999);
  CHECK(f.port.writes == 2);
  f.tick(60000);
  CHECK(f.port.writes == 3);
  f.tick(3600000);
  f.tick(3600001);
  CHECK(f.port.writes == 4 && f.port.line.find(" up=3600 ") != std::string::npos);
}

void lateReader() {
  Fixture f;
  f.board.usb = false;
  f.tick(6000);
  f.tick(30000);
  f.tick(7200000);
  CHECK(!f.port.probes && !f.snapshots);
  f.board.usb = true;
  f.port.connected = false;
  f.tick(7201000);
  f.port.connected = true;
  f.tick(7201999);
  CHECK(f.port.probes == 1 && !f.snapshots);
  f.tick(7202000);
  CHECK(f.port.writes == 1 && f.port.line.find(" up=7202 ") != std::string::npos);
  f.board.usb = false;
  f.tick(7232000);
  CHECK(f.port.writes == 1);
  f.board.usb = true;
  f.tick(7233000);
  CHECK(f.port.writes == 2);
}

void busy() {
  Fixture f;
  f.port.space = 0;
  f.tick(6000);
  f.tick(6999);
  CHECK(f.port.probes == 1 && !f.port.writes);
  const std::string expected = "YLGR_READY Ylgr test up=8 oled=1 ble=0 pa=2 sx=-9 power_rc=-1\n";
  f.port.space = (int)expected.size() - 1;
  f.tick(7000);
  CHECK(!f.port.writes);
  ++f.port.space;
  f.tick(8000);
  CHECK(f.port.writes == 1 && f.port.line == expected);
  f.port.space = 256;
  const std::string tooLong(150, 'x');
  f.status.version = tooLong.c_str();
  f.tick(30000);
  CHECK(f.port.writes == 1);
  f.status.version = "Ylgr test";
  f.tick(31000);
  CHECK(f.port.writes == 2);
}

void rollover() {
  Fixture f;
  const uint32_t start = UINT32_MAX - 10000U;
  f.tick(start);
  f.tick(start + 29999U);
  CHECK(f.port.writes == 1);
  f.tick(start + 30000U);
  CHECK(f.port.writes == 2 && f.port.line.find(" up=19 ") != std::string::npos);
  f.tick(30000);
  CHECK(f.port.writes == 2);
  f.tick(start + 60000U);
  CHECK(f.port.writes == 3);
}
}  // namespace

int main() {
  boot();
  lateReader();
  busy();
  rollover();
  std::puts("PASS pager USB boot, periodic reports, late reader, reconnect, TX capacity and rollover");
}
