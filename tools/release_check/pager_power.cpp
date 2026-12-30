// Host-only harness. pager_power.py extracts the .inc files from the pager overlay.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "PagerModes.h"

#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "FAIL line %d at %u ms: %s\n", __LINE__, millis(), #expr); \
  std::exit(1); } } while (false)

static uint32_t now;
static uint32_t millis() { return now; }
struct Board {
  bool usb = false, inhibited = false;
  bool isSleepInhibited() const { return inhibited; }
  bool isExternalPowered() const { return usb; }
} board;
struct Display {
  bool on = false;
  bool isOn() const { return on; }
  void turnOn() { on = true; }
} oled;
struct Link {
  bool enabled = false, phone = false, tcp = false;
  bool isBluetoothConnected() const { return phone; }
} linkState;

#include "power.inc"

struct UITask {
  Display* _display = &oled;
  Link* _interfaceManager = &linkState;
  uint32_t _auto_off = 0, _next_refresh = 0;
  void updateDayNightContrast() {}
  bool hasConnection() const { return linkState.phone || linkState.tcp; }
  bool isBluetoothEnabled() const { return linkState.enabled; }
  void enableBluetooth() { linkState.enabled = true; }
  void disableBluetooth() { linkState.enabled = false; }
  void wakeBleIfAutoSlept();
  char checkDisplayOn(char c);
  #include "members.inc"
  void begin() {
    #include "boot.inc"
  }
  void tick() {
    #include "tick.inc"
  }
} ui_task;

static uint32_t wolfAutoOffMs() { return 1000U * kScrSecs[g_scr_idx]; }
#include "buttons.inc"

// Model the SDK boundary, including the pin levels before and after the sleep call.
#define ESP32
#define CONFIG_IDF_TARGET_ESP32S3
#define HELTEC_LORA_V4
#define DISPLAY_CLASS
enum { LOW, HIGH, PIN_USER_BTN, P_LORA_DIO_1, GPIO_INTR_HIGH_LEVEL, GPIO_INTR_LOW_LEVEL,
       GPIO_INTR_POSEDGE, ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_DOMAIN_VDDSDIO, ESP_PD_OPTION_ON };
using gpio_num_t = int;
struct Mesh {
  bool pending = false;
  bool hasPendingWork() const { return pending; }
} the_mesh;
struct Radio {
  bool rx = true, busy = false, irq = false;
  bool isInRecvMode() const { return rx; }
  bool isReceiving() const { return busy; }
  void notifyWakeupIRQ() { irq = true; }
} radio_driver;
static bool pressed, dio, locked, btnArmed, dioArmed, restored;
static int wolfSleepMux, wakePin, sleeps;
static uint64_t timerUs;
static int gpio_get_level(int pin) { return pin == PIN_USER_BTN ? !pressed : dio; }
static int digitalRead(int pin) { return gpio_get_level(pin); }
static void portENTER_CRITICAL(int*) { CHECK(!locked); locked = true; }
static void portEXIT_CRITICAL(int*) { CHECK(locked && !dioArmed && !btnArmed); locked = false; }
static void gpio_wakeup_enable(int pin, int trigger) {
  CHECK(locked);
  if (pin == PIN_USER_BTN) btnArmed = trigger == GPIO_INTR_LOW_LEVEL;
  else dioArmed = trigger == GPIO_INTR_HIGH_LEVEL;
}
static void gpio_wakeup_disable(int pin) {
  CHECK(locked);
  (pin == PIN_USER_BTN ? btnArmed : dioArmed) = false;
}
static void gpio_set_intr_type(int pin, int trigger) {
  CHECK(locked && pin == P_LORA_DIO_1 && trigger == GPIO_INTR_POSEDGE);
  restored = true;
}
static void delay(int) {}
static void esp_sleep_pd_config(int, int) {}
static void esp_sleep_enable_gpio_wakeup() {}
static void esp_sleep_enable_timer_wakeup(uint64_t us) { timerUs = us; }
static void esp_light_sleep_start() {
  CHECK(locked && dioArmed && btnArmed == !pressed && timerUs == 4500000);
  ++sleeps;
  if (wakePin == PIN_USER_BTN) pressed = true;
  if (wakePin == P_LORA_DIO_1) dio = true;
}
namespace wolfdiag { void noteSleep() { CHECK(!locked && restored); } }
static void sleepStep() {
  #include "sleep.inc"
}
static void expectSleep(bool expected, int wake = 0) {
  const int before = sleeps;
  timerUs = 0;
  restored = false;
  wakePin = wake;
  sleepStep();
  CHECK(!locked && sleeps == before + expected && restored == expected);
}

static void step(uint32_t elapsed, const char* label, bool enabled) {
  now += elapsed;
  ui_task.tick();
  CHECK(ui_task.isBluetoothEnabled() == enabled);
  CHECK(std::strcmp(ui_task.bleLabel(), label) == 0);
}
static void idle() {
  step(900000, "ПОИСК", true);
  step(1, "СОН", false);
}
static void openWindow() {
  step(599999, "СОН", false);
  step(1, "ОКНО", true);
}
static void reconnect(uint32_t start) {
  now = start;
  ui_task.begin();
  idle();
  openWindow();
  step(29999, "ОКНО", true);
  step(1, "СОН", false);
  openWindow();
  linkState.phone = true;
  step(10000, "СВЯЗЬ", true);
  step(910000, "СВЯЗЬ", true);
  CHECK(!ui_task.ble_win_open && !ui_task.ble_auto_slept);
  expectSleep(false);
  linkState.phone = false;
  idle();
}

static void zeroActivity() {
  // The phone disconnects just after the last connected tick wraps to zero.
  now = UINT32_MAX;
  ui_task.setProfileBle(true);
  linkState.phone = true;
  step(1, "СВЯЗЬ", true);
  linkState.phone = false;
  step(900001, "СОН", false);

  now = UINT32_MAX;
  ui_task.begin();
  ui_task.manualBleToggle();  // manual OFF
  step(1, "ВЫКЛ", false);
  ui_task.manualBleToggle();  // manual ON at zero
  idle();

  now = UINT32_MAX - 900001;
  ui_task.begin();
  idle();
  board.usb = true;
  step(1, "ПОИСК", true);     // USB host wakes BLE at zero
  board.usb = false;
  idle();

  reconnect(0);                 // boot at zero
  reconnect(0U - 1500001U);     // first window starts at zero
  reconnect(0U - 1530001U);     // missed window ends at zero
  std::puts("PASS BLE tick zero at disconnect, manual ON, USB wake, boot and window deadlines");
}

static void chargeAndRate() {
  const auto samples = [](int mv, int count) {
    for (int i = 0; i < count; ++i) {
      now += 5000;
      wolfPowerSample(mv, now);
    }
  };
  board.usb = false;
  samples(3700, 10);
  CHECK(!wolfExtPower() && wolfBattMedianMv() == 3700);
  samples(3900, 1);          // a single outlier is not a connection
  samples(3700, 10);
  CHECK(!wolfExtPower());
  samples(3769, 6);
  CHECK(!wolfExtPower());
  samples(3700, 10);
  samples(3770, 5);
  CHECK(wolfExtPower() && !board.isExternalPowered());
  samples(3731, 6);
  CHECK(wolfExtPower());
  samples(3730, 6);
  CHECK(!wolfExtPower());
  samples(3800, 6);
  CHECK(wolfExtPower());
  samples(3730, 6);
  CHECK(!wolfExtPower());
  float rate = 0;
  int hours = 0;
  CHECK(!wolfBattRate(90, 88, 1799, rate, hours));
  CHECK(!wolfBattRate(90, 89, 1800, rate, hours));
  CHECK(!wolfBattRate(88, 90, 3600, rate, hours));
  CHECK(wolfBattRate(90, 88, 1800, rate, hours) && rate == 4.0f && hours == 22);
  std::puts("PASS charger median, 69/70 mV, 39/40 mV and discharge estimates with synthetic data");
}

int main() {
  CHECK(g_profile == ylgr::Phone && g_ble_win_on && !g_scr_usb_on);
  reconnect(1000);
  reconnect(UINT32_MAX - 1000);     // wrap during idle
  reconnect(UINT32_MAX - 950000);   // wrap while waiting for an opening
  reconnect(UINT32_MAX - 1510000);  // wrap inside a 30 s window
  std::puts("PASS BLE idle >900 s, 600 s wait, missed 30 s window, second window, link and wrap");

  board.usb = true;
  step(1, "ПОИСК", true);
  step(950000, "ПОИСК", true);
  board.usb = false;
  for (int i = 0; i < 15; ++i) {
    now += 5000;
    wolfPowerSample(i < 10 ? 3700 : 3770, now);
  }
  CHECK(wolfExtPower() && !board.isExternalPowered());
  step(825000, "ПОИСК", true);
  step(1, "СОН", false);
  expectSleep(true, PIN_USER_BTN);
  step(0, "ПОИСК", true);
  CHECK(oled.on);
  pressed = oled.on = false;
  expectSleep(false);
  idle();
  pressed = true;
  expectSleep(false);
  CHECK(oled.on && ui_task.isBluetoothEnabled());
  pressed = oled.on = false;
  expectSleep(false);
  std::puts("PASS USB host wake and unplug, simulated charger, button before and during sleep");

  idle();
  openWindow();
  ui_task.manualBleToggle();
  board.usb = true;
  step(650000, "ВЫКЛ", false);
  board.usb = false;
  CHECK(ui_task.checkDisplayOn('x') == 0 && oled.on);
  step(650000, "ВЫКЛ", false);
  oled.on = false;
  ui_task.manualBleToggle();
  idle();
  g_ble_win_on = 0;
  step(1200000, "СОН", false);
  ui_task.setProfileBle(false);
  g_ble_win_on = 1;
  step(650000, "ВЫКЛ", false);
  std::puts("PASS manual OFF during advertising survives USB and button, window OFF, profile OFF");

  now = 15000;
  expectSleep(false);
  ++now;
  expectSleep(true);
  for (bool* gate : {&board.usb, &oled.on, &the_mesh.pending, &radio_driver.busy, &dio}) {
    *gate = true;
    expectSleep(false);
    *gate = false;
  }
  radio_driver.rx = false;
  expectSleep(false);
  radio_driver.rx = true;
  expectSleep(true, P_LORA_DIO_1);
  CHECK(radio_driver.irq);
  dio = false;
  pressed = true;
  expectSleep(false);
  CHECK(oled.on && !ui_task.isBluetoothEnabled());
  oled.on = false;
  now += 3000;
  expectSleep(false);
  ++now;
  expectSleep(true);
  std::puts("PASS Light Sleep gates, held button, 4.5 s timer, DIO1 wake and rising-edge restore");

#ifdef YLGR_WIFI_GATES
  pressed = false;
  now = 100000;
  ui_task.begin();
  board.inhibited = true;
  linkState.tcp = true;
  idle();
  step(1, "СОН", false);
  expectSleep(false);
  step(599999, "ОКНО", true);
  step(30000, "СОН", false);
  linkState.tcp = false;
  expectSleep(false); // Wi-Fi reconnect still owns the inhibit flag.
  board.inhibited = false;
  expectSleep(true);
  std::puts("PASS Wi-Fi transport does not wake BLE or block auto-off, inhibit gates Light Sleep");
#endif
  zeroActivity();
  chargeAndRate();
  std::puts("LIMIT Virtual inputs only. No BLE stack, RF, physical sleep, energy or real-time measurements.");
}
