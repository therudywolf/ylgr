// Real UITask control flow, simulated clock, GPIO-free display and shutdown.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

static unsigned failures;
#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "FAIL line %d at %u ms: %s\n", __LINE__, now, #expr); \
  ++failures; } } while (false)

static uint32_t now;
static uint32_t millis() { return now; }
static uint8_t g_scr_idx;
static void wolfScrLoad() {}
#include "timeout.inc"

struct Display {
  bool on = true;
  bool isOn() const { return on; }
  void turnOff() { on = false; }
  bool isEink() const { return false; }
  void startFrame() {}
  void endFrame() {}
} screen;
struct HomeScreen {
  bool active = false;
  bool isCoverageWalkActive() const { return active; }
  void cancelReaction() {}
} coverage;
struct Mesh {
  unsigned rescued = 0;
  bool busy = false;
  void enterCLIRescue() { ++rescued; }
  bool isSosActive() const { return busy; }
} the_mesh;
struct Board {
  bool usb = false;
  bool isExternalPowered() const { return usb; }
} board;

namespace cyber { void flatBattery(Display&) {} }
static void delay(int) {}
#define AUTO_SHUTDOWN_MILLIVOLTS 3400
static unsigned samples, stops;
static uint16_t voltage = 3399;
static uint16_t wolfBattMedianMv() { ++samples; return voltage; }
static void shutdown() { ++stops; }

struct UITask {
  uint32_t ui_started_at = 1000, next_batt_chck = 0, _auto_off = 0;
  bool _rescueOpen = true, _inputOverlay = false;
  Display* _display = &screen;
  HomeScreen* home = &coverage;
  char handleLongPress(char);
  void loop();
  void checkScreen() {
    #include "screen.inc"
  }
  void battery() {
    #include "battery.inc"
  }
};
#include "rescue.inc"

static void rescue() {
  UITask ui;
  now = ui.ui_started_at + 7999;
  ui.loop();
  CHECK(ui.handleLongPress('L') == 0 && the_mesh.rescued == 1);
  ++now;
  ui.loop();
  CHECK(ui.handleLongPress('L') == 'L');
  now = UINT32_MAX;
  ui.loop();
  now = ui.ui_started_at + 5;
  ui.loop();
  CHECK(ui.handleLongPress('L') == 'L');
  screen.on = false;
  CHECK(ui.handleLongPress('L') == 0 && the_mesh.rescued == 1);
}

static void screenTimeout() {
  UITask ui;
  for (g_scr_idx = 0; g_scr_idx < 5; ++g_scr_idx) {
    now = UINT32_MAX - 9000;
    screen.on = coverage.active = true;
    CHECK(wolfAutoOffMs() == 1000U * kScrSecs[g_scr_idx]);
    ui.checkScreen();
    coverage.active = false;
    now += 1000U * kScrSecs[g_scr_idx] - 1;
    ui.checkScreen();
    CHECK(screen.on);
    ++now;
    ui.checkScreen();
    CHECK(!screen.on);
  }
}

static void battery() {
  UITask ui;
  now = UINT32_MAX - 6000;
  ui.next_batt_chck = now - 1;
  ui.battery();
  ++now;
  ui.battery();
  ++now;
  ui.battery();
  CHECK(samples == 1 && stops == 0);
  now += 7997;
  ui.battery();
  CHECK(samples == 1 && stops == 0);
  ++now;
  ui.battery();
  CHECK(samples == 2 && stops == 0);
  the_mesh.busy = true;
  now += 8000;
  ui.battery();
  CHECK(samples == 3 && stops == 0);
  the_mesh.busy = false;
  board.usb = true;
  now += 8000;
  ui.battery();
  board.usb = false;
  for (uint16_t mv : {3399, 3399, 3400, 3399, 3399, 0, 3399, 3399}) {
    voltage = mv;
    now += 8000;
    ui.battery();
    CHECK(!stops);
  }
  now += 8000;
  ui.battery();
  CHECK(stops == 1);
}

int main() {
  rescue();
  screenTimeout();
  battery();
  if (failures) return 1;
  std::puts("PASS boot-only rescue, pocket lock, all five OLED timeouts after coverage and wrap");
  std::puts("PASS low battery: 8 s cadence, three samples, USB, threshold, absent reading, busy guard");
  std::puts("LIMIT Virtual clock, display, voltage and shutdown only.");
}
