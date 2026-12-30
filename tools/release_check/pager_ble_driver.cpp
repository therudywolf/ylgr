// Host-only SDK boundary. The queue, timer checks and callbacks come from the driver.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static uint32_t now;
static uint32_t millis() { return now; }
#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "FAIL line %d at %u ms: %s\n", __LINE__, now, #expr); \
  std::exit(1); } } while (false)
#define BLE_DEBUG_PRINTLN(...) {}
constexpr int MAX_FRAME_SIZE = 172, pdTRUE = 1;
struct StaticQueue_t {};
using QueueHandle_t = StaticQueue_t*;
static QueueHandle_t xQueueCreateStatic(int, size_t, uint8_t*, QueueHandle_t q) { return q; }
static void xQueueReset(QueueHandle_t) {}
static int xQueueReceive(QueueHandle_t, void*, int) { return 0; }
struct esp_ble_gatts_cb_param_t;
struct esp_ble_auth_cmpl_t { bool success; };
struct BLEService { void start() {} void stop() {} };
struct BLECharacteristic {
  int sent = 0;
  void setValue(uint8_t*, size_t) {}
  void notify() { ++sent; }
};
struct BLEServer {
  int peers = 0, starts = 0, low = 0, high = 0;
  int getConnId() const { return 0; }
  int getConnectedCount() const { return peers; }
  void disconnect(int) { peers = 0; }
  BLEServer* getAdvertising() { return this; }
  void setMinInterval(int n) { low = n; }
  void setMaxInterval(int n) { high = n; }
  void start() { ++starts; }
  void stop() {}
};

#include "driver.inc"

struct Fixture {
  BLEServer server;
  BLEService service;
  BLECharacteristic tx;
  SerialBLEInterface ble;
  explicit Fixture(uint32_t start) {
    now = start;
    ble.pServer = &server;
    ble.pService = &service;
    ble.pTxCharacteristic = &tx;
    ble.enable();
  }
  void tick(uint32_t elapsed = 0) {
    now += elapsed;
    uint8_t dest[MAX_FRAME_SIZE];
    CHECK(ble.checkRecvFrame(dest) == 0);
  }
  void connect() {
    server.peers = 1;
    ble.onAuthenticationComplete({true});
    tick();
  }
  void enqueue() {
    const uint8_t data = 1;
    CHECK(ble.writeFrame(&data, 1) == 1);
  }
};

static void writes() {
  Fixture f(0xffffff00U);
  f.connect();
  f.enqueue();
  f.tick();
  CHECK(f.tx.sent == 1);
  f.ble.disable();
  now = 100;  // 356 ms after the previous notification
  f.ble.enable();
  f.connect();
  CHECK(!f.ble.isWriteBusy());
  f.enqueue();
  f.tick();
  CHECK(f.tx.sent == 2);

  Fixture g(0U - 20U);
  g.connect();
  g.enqueue();
  g.tick();
  g.enqueue();
  g.tick(1);
  CHECK(g.ble.isWriteBusy() && g.tx.sent == 1);
  g.tick(58);
  CHECK(g.ble.isWriteBusy() && g.tx.sent == 1);
  ++now;
  CHECK(!g.ble.isWriteBusy());
  g.tick();
  CHECK(g.tx.sent == 2);
}

static void restart(uint32_t when, bool delayed = false) {
  Fixture f(when - 120001U);
  f.tick(120001);
  CHECK(f.server.starts == 2 && f.server.low == 1600 && f.server.high == 2400);
  f.connect();
  f.server.peers = 0;
  f.ble.onDisconnect(&f.server);
  if (!delayed) f.tick();
  f.tick(999);
  CHECK(f.server.starts == 2);
  f.tick(1);
  CHECK(f.server.starts == 3 && f.server.low == 160 && f.server.high == 320);
  f.tick(1000);
  CHECK(f.server.starts == 3);
}

int main() {
  writes();
  std::puts("PASS BLE notification spacing at 59/60 ms and reconnect across wrap");
  restart(0U - 1000U);  // deadline at zero
  restart(0U - 500U);   // deadline across wrap
  restart(0);           // disconnect at zero
  restart(123456, true);
  std::puts("PASS BLE advertising restart at 999/1000 ms, zero, wrap and delayed polling");
  std::puts("LIMIT Virtual clock and SDK stubs. No phone, BLE stack or power measurement.");
}
